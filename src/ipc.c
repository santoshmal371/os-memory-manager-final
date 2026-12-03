/* ipc.c - pipe messaging (Member 2)
 *
 * Every message is a fixed-size struct. write()/read() may transfer fewer
 * bytes than asked, or be interrupted by a signal, so both directions loop
 * until the WHOLE struct has moved. (Structs this small are also written
 * atomically by the kernel when they fit in PIPE_BUF, so messages from
 * different writers never interleave.)
 */
#if defined(_WIN32) && !defined(__CYGWIN__)
#error "ipc.c needs POSIX pipes: build inside WSL2 (see SETUP_WINDOWS_VSCODE.md)"
#endif
#include <errno.h>
#include <stdio.h>
#include <unistd.h>
#include "ipc.h"

_Static_assert(sizeof(PageRequest)  <= PIPE_BUF_SIZE, "PageRequest too large for one pipe message");
_Static_assert(sizeof(PageResponse) <= PIPE_BUF_SIZE, "PageResponse too large for one pipe message");

static int write_full(int fd, const void *buf, size_t len)
{
    const char *p = (const char *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = write(fd, p + done, len - done);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

/* 0 = full message read, 1 = clean EOF before any byte, -1 = error / truncated */
static int read_full(int fd, void *buf, size_t len)
{
    char *p = (char *)buf;
    size_t done = 0;
    while (done < len) {
        ssize_t n = read(fd, p + done, len - done);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        if (n == 0) {
            if (done == 0) return 1;
            errno = EPIPE;                 /* peer vanished mid-message */
            return -1;
        }
        done += (size_t)n;
    }
    return 0;
}

int ipc_create_pipes(int req_pipe[2], int resp_pipe[2])
{
    if (req_pipe == NULL || resp_pipe == NULL) return -1;
    if (pipe(req_pipe) != 0) {
        perror("ipc_create_pipes: request pipe");
        return -1;
    }
    if (pipe(resp_pipe) != 0) {
        perror("ipc_create_pipes: response pipe");
        close(req_pipe[0]);
        close(req_pipe[1]);
        return -1;
    }
    return 0;
}

int ipc_send_request(int pipe_fd, const PageRequest *req)
{
    if (req == NULL) return -1;
    return write_full(pipe_fd, req, sizeof(*req));
}

int ipc_recv_request(int pipe_fd, PageRequest *req)
{
    if (req == NULL) return -1;
    return read_full(pipe_fd, req, sizeof(*req));
}

int ipc_send_response(int pipe_fd, const PageResponse *resp)
{
    if (resp == NULL) return -1;
    return write_full(pipe_fd, resp, sizeof(*resp));
}

int ipc_recv_response(int pipe_fd, PageResponse *resp)
{
    if (resp == NULL) return -1;
    return read_full(pipe_fd, resp, sizeof(*resp));
}
