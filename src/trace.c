/* trace.c - page-trace loading and strace-based capture (Member 2)
 *
 * Trace file format: one non-negative integer per line ('#' comments and
 * blank lines ignored).
 *
 * Capture idea: run the target under strace, keep only the memory-mapping
 * syscalls (mmap, munmap, mprotect, brk, mremap), turn each address into a
 * 4 KiB virtual page number, then renumber pages densely (0,1,2,... in order
 * of first appearance) so the numbers fit the simulator. A call that spans
 * several pages contributes up to MAX_EXPAND_PAGES consecutive pages.
 * This is an approximation of "which pages the program touches" - it uses
 * only what strace can see without hardware support.
 */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "trace.h"

#if !defined(_WIN32) || defined(__CYGWIN__)
#include <sys/wait.h>
#endif

#define PAGE_SHIFT        12
#define MAX_EXPAND_PAGES   4
#define MAP_SLOTS     262144      /* power of two, > 2 * MAX_TRACE_LEN */
#define LINE_BUF        2048

/* ---------------------------------------------------------------- loading */

int trace_load_from_file(const char *filename, long **out_pages, int *out_count)
{
    FILE *fp = NULL;
    long *pages = NULL;
    int count = 0, capacity = 0, rc = -1;
    int line_no = 0;
    char line[128];

    if (filename == NULL || out_pages == NULL || out_count == NULL) return -1;
    *out_pages = NULL;
    *out_count = 0;

    fp = fopen(filename, "r");
    if (fp == NULL) {
        fprintf(stderr, "trace_load_from_file: cannot open '%s': %s\n", filename, strerror(errno));
        goto cleanup;
    }

    while (fgets(line, sizeof(line), fp) != NULL) {
        char *p = line, *end = NULL;
        long value;
        line_no++;
        while (*p == ' ' || *p == '\t') p++;
        if (*p == '\0' || *p == '\n' || *p == '\r' || *p == '#') continue;

        errno = 0;
        value = strtol(p, &end, 10);
        while (end != NULL && (*end == ' ' || *end == '\t' || *end == '\r')) end++;
        if (end == p || errno != 0 || value < 0 || (*end != '\n' && *end != '\0')) {
            fprintf(stderr, "trace_load_from_file: %s line %d: expected a non-negative integer\n", filename, line_no);
            goto cleanup;
        }
        if (count >= MAX_TRACE_LEN) {
            fprintf(stderr, "trace_load_from_file: %s truncated at MAX_TRACE_LEN (%d)\n", filename, MAX_TRACE_LEN);
            break;
        }
        if (count == capacity) {
            int new_cap = capacity ? capacity * 2 : 1024;
            long *grown = (long *)realloc(pages, (size_t)new_cap * sizeof(long));
            if (grown == NULL) {
                fprintf(stderr, "trace_load_from_file: out of memory\n");
                goto cleanup;
            }
            pages = grown;
            capacity = new_cap;
        }
        pages[count++] = value;
    }

    if (count == 0) {
        fprintf(stderr, "trace_load_from_file: %s contains no page numbers\n", filename);
        goto cleanup;
    }
    *out_pages = pages;
    *out_count = count;
    pages = NULL;                      /* ownership passed to the caller */
    rc = 0;

cleanup:
    if (fp != NULL) fclose(fp);
    free(pages);
    return rc;
}

/* ------------------------------------------------------- strace converter */

typedef struct { unsigned long key; int id; int used; } MapSlot;

static int map_get_id(MapSlot *map, int *next_id, unsigned long key)
{
    unsigned long h = (key * 2654435761UL) & (MAP_SLOTS - 1);
    while (map[h].used && map[h].key != key)
        h = (h + 1) & (MAP_SLOTS - 1);
    if (!map[h].used) {
        map[h].used = 1;
        map[h].key  = key;
        map[h].id   = (*next_id)++;
    }
    return map[h].id;
}

static int is_memory_call(const char *name)
{
    return strcmp(name, "mmap") == 0 || strcmp(name, "munmap") == 0 ||
           strcmp(name, "mprotect") == 0 || strcmp(name, "brk") == 0 ||
           strcmp(name, "mremap") == 0;
}

/* Extracts (address, length) from one strace line. Returns 1 if usable. */
static int parse_line(const char *line, unsigned long *addr, unsigned long *len)
{
    const char *p = line;
    char name[16];
    size_t n = 0;
    const char *args, *close_paren, *eq, *comma;
    int have = 0;

    while (isdigit((unsigned char)*p)) p++;                 /* "1234 mmap(...)" pid prefix */
    if (*p == '[') { while (*p && *p != ']') p++; if (*p) p++; }   /* "[pid 1234] mmap(...)" */
    while (*p == ' ') p++;

    while (*p && *p != '(' && n < sizeof(name) - 1) name[n++] = *p++;
    name[n] = '\0';
    if (*p != '(' || !is_memory_call(name)) return 0;
    args = p + 1;

    if (args[0] == '0' && args[1] == 'x') {                 /* explicit address argument */
        *addr = strtoul(args, NULL, 16);
        have = 1;
    } else {                                                /* mmap(NULL,..) / brk(NULL): use return value */
        close_paren = strrchr(line, ')');
        if (close_paren != NULL && (eq = strstr(close_paren, " = 0x")) != NULL) {
            *addr = strtoul(eq + 3, NULL, 16);
            have = 1;
        }
    }
    if (!have || *addr < 0x1000UL) return 0;

    *len = 0;
    if (strcmp(name, "brk") != 0 && (comma = strchr(args, ',')) != NULL) {
        char *end = NULL;
        unsigned long v;
        while (*(comma + 1) == ' ') comma++;
        v = strtoul(comma + 1, &end, 10);
        if (end != comma + 1) *len = v;
    }
    return 1;
}

int trace_parse_strace_output(const char *raw_file, const char *output_file)
{
    FILE *in = NULL, *out = NULL;
    MapSlot *map = NULL;
    char line[LINE_BUF];
    int next_id = 0, written = 0, rc = -1;

    if (raw_file == NULL || output_file == NULL) return -1;

    in = fopen(raw_file, "r");
    if (in == NULL) {
        fprintf(stderr, "trace_parse_strace_output: cannot open '%s': %s\n", raw_file, strerror(errno));
        goto cleanup;
    }
    out = fopen(output_file, "w");
    if (out == NULL) {
        fprintf(stderr, "trace_parse_strace_output: cannot write '%s': %s\n", output_file, strerror(errno));
        goto cleanup;
    }
    map = (MapSlot *)calloc(MAP_SLOTS, sizeof(MapSlot));
    if (map == NULL) {
        fprintf(stderr, "trace_parse_strace_output: out of memory\n");
        goto cleanup;
    }

    while (fgets(line, sizeof(line), in) != NULL && written < MAX_TRACE_LEN) {
        unsigned long addr = 0, len = 0, pages, k;
        if (!parse_line(line, &addr, &len)) continue;
        pages = len ? (len + (1UL << PAGE_SHIFT) - 1) >> PAGE_SHIFT : 1;
        if (pages > MAX_EXPAND_PAGES) pages = MAX_EXPAND_PAGES;
        for (k = 0; k < pages && written < MAX_TRACE_LEN; k++) {
            fprintf(out, "%d\n", map_get_id(map, &next_id, (addr >> PAGE_SHIFT) + k));
            written++;
        }
    }

    if (written == 0) {
        fprintf(stderr, "trace_parse_strace_output: no memory syscalls found in '%s'\n", raw_file);
        goto cleanup;
    }
    rc = 0;

cleanup:
    if (in  != NULL) fclose(in);
    if (out != NULL) fclose(out);
    free(map);
    return rc;
}

/* ---------------------------------------------------------------- capture */

int trace_capture_strace(const char *target_cmd, const char *output_file)
{
#if defined(_WIN32) && !defined(__CYGWIN__)
    (void)target_cmd; (void)output_file;
    fprintf(stderr, "trace_capture_strace: strace is not available on native Windows; use WSL2\n");
    return -1;
#else
    char raw_path[512];
    char cmd[LINE_BUF];
    int status, rc = -1;

    if (target_cmd == NULL || output_file == NULL || target_cmd[0] == '\0') return -1;
    if (strchr(output_file, '\'') != NULL || strlen(output_file) > 400) {
        fprintf(stderr, "trace_capture_strace: unsupported output file name\n");
        return -1;
    }
    if (system("command -v strace >/dev/null 2>&1") != 0) {
        fprintf(stderr, "trace_capture_strace: strace not found (WSL2/Ubuntu: sudo apt install strace)\n");
        return -1;
    }

    snprintf(raw_path, sizeof(raw_path), "%s.strace.raw", output_file);
    if (snprintf(cmd, sizeof(cmd),
                 "strace -f -o '%s' -e trace=mmap,munmap,mprotect,brk,mremap %s >/dev/null 2>&1",
                 raw_path, target_cmd) >= (int)sizeof(cmd)) {
        fprintf(stderr, "trace_capture_strace: command too long\n");
        return -1;
    }

    status = system(cmd);              /* target_cmd is run by the shell: only pass trusted commands */
    if (status == -1) {
        perror("trace_capture_strace: system");
        goto cleanup;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) != 0)
        fprintf(stderr, "trace_capture_strace: warning: command exited with status %d\n", WEXITSTATUS(status));

    rc = trace_parse_strace_output(raw_path, output_file);

cleanup:
    remove(raw_path);
    return rc;
#endif
}
