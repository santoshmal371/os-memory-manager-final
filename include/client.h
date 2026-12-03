#ifndef CLIENT_H
#define CLIENT_H

/* Runs inside a fork()ed child. Sends one PageRequest per entry of pages[],
 * waits for each PageResponse, then closes both pipe ends.
 * Returns 0 if every response was valid, -1 otherwise. */
int client_run(int client_id, int req_fd, int resp_fd, const long *pages, int count);

#endif
