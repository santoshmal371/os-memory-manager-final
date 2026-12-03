# Works with MSYS2 (UCRT64/MINGW64) `make`, WSL2/Ubuntu, or Linux.
CC      = gcc
CFLAGS  = -std=gnu11 -Wall -Wextra -g -Iinclude -pthread -MMD -MP
LDFLAGS = -pthread
# Extra flags without losing the defaults, e.g.:  make clean && make EXTRA_CFLAGS=-DMOCK_ALGO
CFLAGS += $(EXTRA_CFLAGS)

ifeq ($(OS),Windows_NT)
  EXE = .exe
else
  EXE =
endif

BUILD     := build
ALL_SRCS  := $(wildcard src/*.c)
TEST_ONLY := src/test_algorithms.c src/test_ipc_trace.c
MAIN_SRCS := $(filter-out $(TEST_ONLY),$(ALL_SRCS))
# Mock build (make EXTRA_CFLAGS=-DMOCK_ALGO): the mock lives in manager.c, so drop the real algorithms.c
ifneq (,$(findstring MOCK_ALGO,$(EXTRA_CFLAGS)))
  MAIN_SRCS := $(filter-out src/algorithms.c,$(MAIN_SRCS))
endif
ALL_OBJS  := $(patsubst src/%.c,$(BUILD)/%.o,$(ALL_SRCS))
MAIN_OBJS := $(patsubst src/%.c,$(BUILD)/%.o,$(MAIN_SRCS))

# Test harness = Member 1 files only (it has its own sync stubs and main()).
TEST_SRCS := src/test_algorithms.c src/frame_table.c src/algorithms.c src/metrics.c
TEST_OBJS := $(patsubst src/%.c,$(BUILD)/%.o,$(TEST_SRCS))

IPC_TEST_SRCS := src/test_ipc_trace.c src/ipc.c src/sync.c src/trace.c src/frame_table.c
IPC_TEST_OBJS := $(patsubst src/%.c,$(BUILD)/%.o,$(IPC_TEST_SRCS))

SAN_BASE  = -std=gnu11 -Wall -Wextra -Iinclude -pthread -g -O1
TSAN      = -fsanitize=thread
ASAN      = -fsanitize=address,undefined

TARGETS := test_algorithms$(EXE)
# Full binary appears automatically once Member 2's manager.c is in src/.
ifneq ($(wildcard src/manager.c),)
  TARGETS += memmgr$(EXE)
endif

.PHONY: all test test-ipc clean dirs test-tsan test-asan test-valgrind tsan asan valgrind
all: dirs $(TARGETS)

dirs:
	@mkdir -p $(BUILD) results traces

$(BUILD)/%.o: src/%.c | dirs
	$(CC) $(CFLAGS) -c $< -o $@

test_algorithms$(EXE): $(TEST_OBJS)
	$(CC) $^ -o $@ $(LDFLAGS)

memmgr$(EXE): $(MAIN_OBJS)
	$(CC) $^ -o $@ $(LDFLAGS)

test: dirs test_algorithms$(EXE)
	./test_algorithms$(EXE)

# Second-half unit checks (sync, ipc, trace); needs src/ipc.c sync.c trace.c
test-ipc: dirs test_ipc_trace$(EXE)
	./test_ipc_trace$(EXE)

test_ipc_trace$(EXE): $(IPC_TEST_OBJS)
	$(CC) $^ -o $@ $(LDFLAGS)

# ---- Linux/WSL2 only (not available on native MinGW) ----
test-tsan: dirs
	$(CC) $(SAN_BASE) $(TSAN) $(TEST_SRCS) -o test_tsan
	./test_tsan

test-asan: dirs
	$(CC) $(SAN_BASE) $(ASAN) $(TEST_SRCS) -o test_asan
	./test_asan

test-valgrind: dirs test_algorithms$(EXE)
	valgrind --leak-check=full --error-exitcode=9 ./test_algorithms$(EXE)

tsan: dirs
	$(CC) $(SAN_BASE) $(TSAN) $(MAIN_SRCS) -o memmgr_tsan
asan: dirs
	$(CC) $(SAN_BASE) $(ASAN) $(MAIN_SRCS) -o memmgr_asan
# ARGS = memmgr arguments, e.g.  make valgrind ARGS="3 8 all"
ARGS ?= 3 8 all
valgrind: all
	valgrind --leak-check=full --trace-children=yes --error-exitcode=9 ./memmgr$(EXE) $(ARGS)

clean:
	rm -rf $(BUILD) test_algorithms$(EXE) test_ipc_trace$(EXE) memmgr$(EXE) test_tsan test_asan memmgr_tsan memmgr_asan

-include $(wildcard $(BUILD)/*.d)
