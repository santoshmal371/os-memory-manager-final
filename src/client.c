/* client.c - simulated client process (Member 2)
 *
 * Runs in a fork()ed child. Lock-step protocol, one request at a time:
 *      send PageRequest  ->  wait for PageResponse  ->  next page
 * Lock-step means a pipe can never fill up, so neither side can deadlock on
 * a full buffer. When finished the client close()s its pipe ends; closing the
 * request pipe is how the manager learns "no more requests" (it sees EOF).
 */
#include <unistd.h>
#include "memmgr.h"
#include "ipc.h"
#include "client.h"

int client_run(int client_id, int req_fd, int resp_fd, const long *pages, int count)
{
    int rc = 0;
    int i;

    if (pages == NULL || count < 0) {
        rc = -1;
        goto cleanup;
    }

    for (i = 0; i < count; i++) {
        PageRequest  req;
        PageResponse resp;

        req.pid       = client_id;
        req.page_num  = (int)pages[i];
        req.timestamp = (long)i;           /* logical per-client sequence number */

        if (ipc_send_request(req_fd, &req) != 0) { rc = -1; goto cleanup; }
        if (ipc_recv_response(resp_fd, &resp) != 0) { rc = -1; goto cleanup; }   /* 1 (EOF) = manager died */

        /* the answer must belong to the question we asked, and not be an error */
        if (resp.pid != req.pid || resp.page_num != req.page_num || resp.fault < 0) {
            rc = -1;
            goto cleanup;
        }
    }

cleanup:
    close(req_fd);
    close(resp_fd);
    return rc;
}
