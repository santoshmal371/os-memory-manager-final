#ifndef IPC_H
#define IPC_H

#include "memmgr.h"

/* Pipe-based messaging between client processes and the manager.
 * Messages are fixed-size structs, always sent/received WHOLE (loops handle
 * short reads/writes and EINTR).
 *
 * Return codes follow the contract (0 = success, -1 = error) with ONE
 * documented addition for the recv functions:
 *    1 = clean end-of-stream (peer closed its end, no partial message).
 * A stream that ends in the middle of a message is an error (-1, errno=EPIPE). */

int ipc_create_pipes(int req_pipe[2], int resp_pipe[2]);
int ipc_send_request(int pipe_fd, const PageRequest *req);
int ipc_recv_request(int pipe_fd, PageRequest *req);
int ipc_send_response(int pipe_fd, const PageResponse *resp);
int ipc_recv_response(int pipe_fd, PageResponse *resp);

#endif
