#ifndef TRACE_H
#define TRACE_H

#include "memmgr.h"

/* TRACE FILE FORMAT: plain text, ONE non-negative integer page number per
 * line. Blank lines and lines starting with '#' are ignored. */

/* Loads a trace. On success *out_pages is a malloc'd array (caller free()s it)
 * and *out_count its length (capped at MAX_TRACE_LEN, with a warning). */
int trace_load_from_file(const char *filename, long **out_pages, int *out_count);

/* Runs target_cmd under strace and writes a page trace to output_file.
 * Needs Linux/WSL2 + the strace package; otherwise returns -1 with a message. */
int trace_capture_strace(const char *target_cmd, const char *output_file);

/* Extra (additive): the strace-text -> page-trace converter used by the
 * function above, exposed so it can be unit-tested without strace installed. */
int trace_parse_strace_output(const char *raw_file, const char *output_file);

#endif
