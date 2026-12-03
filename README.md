# Concurrent Memory Manager

A memory manager written in C that simulates how an operating system handles page replacement. Multiple client processes share a fixed pool of memory frames, and when memory is full, one of five algorithms decides which page to remove.

Built for CSC-251L Operating Systems Lab — Fall 2026  
**Team:** Memory Mavericks | Sukkur IBA University

---

## What This Project Does

When a program needs a page that isn't in memory, a **page fault** occurs. The OS has to load it in — but if memory is full, it first has to kick something out. Which page gets kicked out depends on the algorithm. This project implements and compares five of them:

- **FIFO** — evicts whichever page has been sitting in memory the longest
- **LRU** — evicts the page that hasn't been used for the longest time
- **Optimal** — evicts the page that won't be needed again for the longest time (requires knowing the future — theoretical best case)
- **Clock** — a practical approximation of LRU using a circular sweep
- **LRU-K** — like LRU but looks at the last K accesses, not just the most recent one

The manager forks one process per client, each sending page requests through pipes. A mutex and semaphore protect the shared frame table so everything stays safe under concurrent access.

---

## Requirements

You need **WSL2 (Ubuntu)** on Windows. The program uses `fork()` and POSIX pipes which don't work on native Windows.

Install everything you need by running this once inside your WSL terminal:

```bash
sudo apt update
sudo apt install -y build-essential gdb valgrind strace make python3 python3-matplotlib
```

---

## Getting Started

Open VS Code, connect to WSL, open a terminal, and go to the project folder:

```bash
cd ~/os-memory-manager
```

Build the project:

```bash
make
```

If the build passes with zero warnings, you're good to go.

---

## Running the Program

```bash
./memmgr [num_clients] [num_frames] [algorithm] [trace_file]
```

| Argument | What it does | Example values |
|---|---|---|
| `num_clients` | How many client processes to run | `1`, `5`, `10` |
| `num_frames` | How many memory frames to use | `3`, `8`, `12` |
| `algorithm` | Which algorithm to run | `fifo`, `lru`, `optimal`, `clock`, `lru_k`, `all` |
| `trace_file` | Optional file with page numbers to request | `traces/sample.txt` |

All arguments are optional — defaults are 2 clients, 8 frames, all algorithms, and a synthetic trace.

**Some examples:**

Run all five algorithms with default settings:
```bash
./memmgr
```

Reproduce the textbook example (3 frames, 1 client):
```bash
./memmgr 1 3 all
```

Run with 5 clients sharing 8 frames:
```bash
./memmgr 5 8 all
```

Run just LRU using a trace file:
```bash
./memmgr 1 8 lru traces/sample.txt
```

> **Note:** Optimal only works with 1 client because it needs to see the entire future trace upfront. If you pass `all` with more than 1 client, Optimal is automatically skipped.

Results are printed to the terminal and saved as a CSV file in `results/`.

---

## Generating Graphs

First run the program with different frame counts and client counts to generate CSV data:

```bash
# Vary the number of frames (1 client) — this feeds the hit ratio vs frames graph
for f in 2 3 4 5 6 8 10 12; do ./memmgr 1 $f all; done

# Vary the number of clients (8 frames) — this shows the thrashing curve
for c in 1 2 3 4 5 6 8 10; do ./memmgr $c 8 all; done
```

Then generate the graphs:

```bash
python3 scripts/plot_results.py
```

PNG files are saved to `results/`. You can find them from Windows Explorer at:
```
\\wsl$\Ubuntu\home\<your-username>\os-memory-manager\results\
```

---

## Running the Tests

Run the algorithm unit tests (checks FIFO, LRU, Optimal, Clock, LRU-K against known values):
```bash
make test
```

Run the IPC, sync and trace unit tests:
```bash
make test-ipc
```

Run the full automated verification (builds, tests, integrated run with 1/2/5/10 clients):
```bash
bash scripts/selfcheck.sh
```

Check for memory leaks:
```bash
make test-valgrind
```

Check for race conditions:
```bash
make test-tsan
```

---

## Project Structure

```
os-memory-manager/
│
├── include/                  Header files (the shared contract between modules)
│   ├── memmgr.h              Constants, enums, structs — never edit this
│   ├── algorithms.h          Algorithm types and function declarations
│   ├── frame_table.h         Frame table struct
│   ├── metrics.h             CSV writer
│   ├── ipc.h                 Pipe communication
│   ├── sync.h                Mutex and semaphore wrappers
│   ├── trace.h               Trace loader
│   └── client.h              Client process
│
├── src/                      Source files
│   ├── algorithms.c          All five page replacement algorithms
│   ├── frame_table.c         Frame pool, mutex, semaphore setup
│   ├── metrics.c             Writes results to CSV
│   ├── manager.c             Main program — forks clients, manages threads
│   ├── client.c              Child process that sends page requests
│   ├── ipc.c                 Pipe send/receive with retry loops
│   ├── sync.c                Lock/unlock and semaphore slot wrappers
│   ├── trace.c               Loads trace files and captures strace output
│   ├── test_algorithms.c     Unit tests for the five algorithms
│   └── test_ipc_trace.c      Unit tests for pipes, sync, and trace
│
├── scripts/
│   ├── selfcheck.sh          Runs the full verification automatically
│   └── plot_results.py       Reads CSVs and generates graphs
│
├── traces/
│   └── sample.txt            Example page reference trace
│
├── results/                  CSV files and graph PNGs appear here after running
├── Makefile                  Builds everything
└── SETUP_WINDOWS_VSCODE.md   Full setup guide for Windows + VS Code + WSL2
```

---

## How It Works Internally

When you run `./memmgr`, the manager:

1. Creates the shared frame table with a mutex and semaphore
2. Forks one child process per client (all forks happen before any threads start)
3. Each client sends page requests through a pipe and waits for a reply
4. The manager starts one handler thread per client
5. Each handler locks the frame table, runs the algorithm, and sends back hit or fault
6. When all clients finish, threads and child processes are cleaned up
7. Results are written to a CSV file

The mutex ensures only one thread modifies the frame table at a time. The semaphore limits how many requests can be in flight simultaneously (max 4). Pages are identified by `(process id, page number)` so two clients requesting page 5 don't interfere with each other.

---

## Team

| Name | Student ID | Role |
|---|---|---|
| Santosh Kumar | 023-24-0203 | Group Leader |
| Reeyan Waseem | 023-24-0138 | Member |
| Mehkan | 023-24-0187 | Member |

**Instructor:** Abbas Mehdi  
**Course:** CSC-251L Operating Systems Lab, Fall 2026  
**Institution:** Sukkur IBA University
