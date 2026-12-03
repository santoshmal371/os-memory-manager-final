/* test_ipc_trace.c - standalone checks for sync, ipc and trace (Member 2)
 * Own main(); excluded from the real binary; built by `make test-ipc`.
 * Run from the project root (uses results/ for temp files). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include "memmgr.h"
#include "frame_table.h"
#include "sync.h"
#include "ipc.h"
#include "trace.h"

static int g_fail = 0;
#define CHECK(cond, name) do { int _ok = (cond); printf("%-52s %s\n", name, _ok ? "PASS" : "FAIL"); if (!_ok) g_fail = 1; } while (0)

static void write_text(const char *path, const char *text)
{
    FILE *f = fopen(path, "w");
    if (f) { fputs(text, f); fclose(f); }
}

static void test_sync(void)
{
    FrameTable ft;
    int v = -1, i;
    frame_table_init(&ft, 4);
    sync_lock(&ft);
    sync_lock(&ft);                       /* recursive: caller may lock around algo_handle_request */
    sync_unlock(&ft);
    sync_unlock(&ft);
    CHECK(1, "sync: nested lock/unlock does not deadlock");
    for (i = 0; i < 4; i++) sync_acquire_slot(&ft);
    sem_getvalue(&ft.slots, &v);
    CHECK(v == 0, "sync: 4 slots acquired -> semaphore at 0");
    CHECK(sem_trywait(&ft.slots) != 0 && errno == EAGAIN, "sync: 5th acquire would block");
    sync_release_slot(&ft);
    sem_getvalue(&ft.slots, &v);
    CHECK(v == 1, "sync: release gives a slot back");
    CHECK(sync_acquire_slot(NULL) == -1, "sync: NULL table -> -1");
    frame_table_destroy(&ft);
}

static void test_ipc(void)
{
    int rq[2], rs[2];
    PageRequest out = {7, 42, 99}, in;
    PageResponse ro = {7, 42, 1, 3}, ri;
    char partial[5] = {1, 2, 3, 4, 5};

    CHECK(ipc_create_pipes(rq, rs) == 0, "ipc: create pipes");
    CHECK(ipc_send_request(rq[1], &out) == 0 && ipc_recv_request(rq[0], &in) == 0 &&
          in.pid == 7 && in.page_num == 42 && in.timestamp == 99, "ipc: request round-trip");
    CHECK(ipc_send_response(rs[1], &ro) == 0 && ipc_recv_response(rs[0], &ri) == 0 &&
          ri.pid == 7 && ri.page_num == 42 && ri.fault == 1 && ri.evicted_frame_id == 3, "ipc: response round-trip");
    close(rq[1]);
    CHECK(ipc_recv_request(rq[0], &in) == 1, "ipc: closed writer -> clean EOF (1)");
    close(rq[0]);
    close(rs[0]);
    close(rs[1]);

    ipc_create_pipes(rq, rs);
    if (write(rq[1], partial, sizeof(partial)) < 0) perror("write");
    close(rq[1]);
    CHECK(ipc_recv_request(rq[0], &in) == -1, "ipc: truncated message -> error (-1)");
    close(rq[0]); close(rs[0]); close(rs[1]);
    CHECK(ipc_send_request(-1, &out) == -1, "ipc: bad fd -> -1");
}

static void test_trace(void)
{
    const char *f1 = "results/test_tmp_trace.txt";
    const char *f2 = "results/test_tmp_bad.txt";
    const char *f3 = "results/test_tmp_empty.txt";
    const char *raw = "results/test_tmp_raw.txt";
    const char *conv = "results/test_tmp_conv.txt";
    long *pages = NULL;
    int count = 0;
    static const long expect[] = {0, 1, 2, 1, 2, 3};

    write_text(f1, "# comment\n5\n\n  7  \n9\r\n");
    CHECK(trace_load_from_file(f1, &pages, &count) == 0 && count == 3 && pages[0] == 5 && pages[1] == 7 && pages[2] == 9,
          "trace: load with comments/blank/CRLF");
    free(pages); pages = NULL;
    write_text(f2, "5\nabc\n");
    CHECK(trace_load_from_file(f2, &pages, &count) == -1 && pages == NULL, "trace: non-numeric line -> -1");
    write_text(f3, "# nothing\n");
    CHECK(trace_load_from_file(f3, &pages, &count) == -1, "trace: empty trace -> -1");
    CHECK(trace_load_from_file("results/does_not_exist.txt", &pages, &count) == -1, "trace: missing file -> -1");
    CHECK(trace_load_from_file(NULL, &pages, &count) == -1, "trace: NULL filename -> -1");

    write_text(raw,
        "1234 brk(NULL) = 0x55d0c0a1b000\n"
        "1234 mmap(NULL, 8192, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANONYMOUS, -1, 0) = 0x7f1234567000\n"
        "1234 munmap(0x7f1234567000, 8192) = 0\n"
        "[pid 1235] mprotect(0x7f1234500000, 4096, PROT_READ) = 0\n"
        "1234 openat(AT_FDCWD, \"/etc/ld.so.cache\", O_RDONLY|O_CLOEXEC) = 3\n"
        "1235 mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, 3, 0) = -1 ENOMEM (Cannot allocate memory)\n"
        "+++ exited with 0 +++\n");
    CHECK(trace_parse_strace_output(raw, conv) == 0 && trace_load_from_file(conv, &pages, &count) == 0 && count == 6,
          "trace: strace text converted (6 page refs)");
    if (count == 6) {
        int i, same = 1;
        for (i = 0; i < 6; i++) if (pages[i] != expect[i]) same = 0;
        CHECK(same, "trace: dense renumbering = 0 1 2 1 2 3");
    }
    free(pages);
    write_text(raw, "no syscalls here\n");
    CHECK(trace_parse_strace_output(raw, conv) == -1, "trace: no memory syscalls -> -1");
    CHECK(trace_capture_strace("", "results/x.txt") == -1, "trace: empty command -> -1");

    remove(f1); remove(f2); remove(f3); remove(raw); remove(conv);
}

int main(void)
{
    test_sync();
    test_ipc();
    test_trace();
    printf("\n%s\n", g_fail ? "SOME IPC/TRACE CHECKS FAILED" : "ALL IPC/TRACE CHECKS PASSED");
    return g_fail;
}
