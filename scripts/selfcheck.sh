#!/usr/bin/env bash
# scripts/selfcheck.sh - one-command proof that this checkout is healthy.
# Run from anywhere:  bash scripts/selfcheck.sh
# Output: console + results/selfcheck_report.txt (keep this file as viva evidence).
# Works in: WSL2/Ubuntu, Linux, MSYS2 (native Windows; fork/TSan/valgrind checks SKIP).
cd "$(dirname "$0")/.." || exit 2
mkdir -p results build traces
LOGDIR=results/logs
mkdir -p "$LOGDIR"
REPORT=results/selfcheck_report.txt
: > "$REPORT"
PASS=0; FAIL=0; SKIP=0
log()  { echo "$*" | tee -a "$REPORT"; }
ok()   { PASS=$((PASS+1)); log "[PASS] $1"; }
bad()  { FAIL=$((FAIL+1)); log "[FAIL] $1"; [ -n "$2" ] && log "       -> fix: $2"; }
skip() { SKIP=$((SKIP+1)); log "[SKIP] $1"; }
has()  { command -v "$1" >/dev/null 2>&1; }

# ------------------------------------------------------------------ 0. platform
log "=== 0. ENVIRONMENT ($(date '+%Y-%m-%d %H:%M:%S')) ==="
UNAME="$(uname -s)"
case "$UNAME" in
  MINGW*|MSYS*|CYGWIN*) PLATFORM="windows-native"; EXE=".exe" ;;
  Linux) if grep -qi microsoft /proc/version 2>/dev/null; then PLATFORM="wsl"; else PLATFORM="linux"; fi; EXE="" ;;
  *) PLATFORM="other"; EXE="" ;;
esac
log "platform : $PLATFORM ($(uname -sr))"
log "folder   : $(pwd)"
has gcc && log "gcc      : $(gcc --version | head -1)"
has make && log "make     : $(make --version | head -1)"
if [ "$PLATFORM" = "wsl" ]; then
  case "$(pwd)" in
    /mnt/*) bad "project is on the Windows drive ($(pwd))" "move it: cp -r . ~/os-memory-manager && cd ~/os-memory-manager (slow I/O, broken permissions, clock skew on /mnt/c)";;
    *) ok "project lives on the Linux filesystem" ;;
  esac
fi
if [ "$PLATFORM" = "windows-native" ]; then
  log "NOTE     : native Windows cannot run fork()/strace/valgrind/TSan. Member 1 work is fine here; Member 2 + integration need WSL2."
fi

# ------------------------------------------------------------------ 1. tools
log ""; log "=== 1. TOOLCHAIN ==="
has gcc  && ok "gcc found"  || bad "gcc missing"  "WSL: sudo apt install build-essential | MSYS2: pacman -S mingw-w64-ucrt-x86_64-gcc"
has make && ok "make found" || bad "make missing" "WSL: sudo apt install build-essential | MSYS2: pacman -S make"
for t in gdb python3; do has $t && ok "$t found" || skip "$t missing (optional; needed for debugging / plotting)"; done
if [ "$PLATFORM" = "wsl" ] || [ "$PLATFORM" = "linux" ]; then
  for t in valgrind strace; do has $t && ok "$t found" || bad "$t missing" "sudo apt install $t"; done
else
  skip "valgrind/strace not available on native Windows"
fi

# ------------------------------------------------------------------ 2. line endings
log ""; log "=== 2. LINE ENDINGS (CRLF breaks Makefile and .sh) ==="
CRLF=$(grep -lU $'\r' Makefile scripts/*.sh src/*.c include/*.h 2>/dev/null)
[ -z "$CRLF" ] && ok "no CRLF in Makefile/scripts/src/include" || bad "CRLF found in: $CRLF" "dos2unix <file>  (or: sed -i 's/\\r$//' <file>), then git config core.autocrlf input"

# ------------------------------------------------------------------ 3. hierarchy
log ""; log "=== 3. FILE HIERARCHY ==="
M1="include/memmgr.h include/frame_table.h include/algorithms.h include/metrics.h src/frame_table.c src/algorithms.c src/metrics.c src/test_algorithms.c Makefile"
M2="include/ipc.h include/sync.h include/trace.h src/ipc.c src/sync.c src/trace.c src/client.c src/manager.c"
for f in $M1; do [ -f "$f" ] && ok "M1 file: $f" || bad "M1 file missing: $f" "restore from Member 1's zip"; done
M2_PRESENT=0
for f in $M2; do
  if [ -f "$f" ]; then ok "M2 file: $f"; M2_PRESENT=$((M2_PRESENT+1)); else skip "M2 file not merged yet: $f"; fi
done
[ -d traces ] && [ -d results ] && [ -d scripts ] && ok "folders traces/ results/ scripts/ exist" || bad "folder missing" "mkdir -p traces results scripts"
FULL=0; [ "$M2_PRESENT" -eq 8 ] && FULL=1
[ "$FULL" -eq 1 ] && log "tree state: FULL (both halves merged)" || log "tree state: PARTIAL ($M2_PRESENT/8 Member 2 files present)"

# ------------------------------------------------------------------ 4. contract (compiler-proven)
log ""; log "=== 4. CONTRACT CHECK (compiler proves names, types, constants) ==="
{
echo '#include <stddef.h>'
echo '#include "memmgr.h"'
echo '#include "frame_table.h"'
echo '#include "algorithms.h"'
echo '#include "metrics.h"'
[ -f include/ipc.h ]   && echo '#include "ipc.h"'
[ -f include/sync.h ]  && echo '#include "sync.h"'
[ -f include/trace.h ] && echo '#include "trace.h"'
cat <<'CEOF'
_Static_assert(MAX_FRAMES==64,"MAX_FRAMES");   _Static_assert(MAX_CLIENTS==16,"MAX_CLIENTS");
_Static_assert(MAX_TRACE_LEN==100000,"MAX_TRACE_LEN"); _Static_assert(LRU_K_VALUE==2,"LRU_K_VALUE");
_Static_assert(PIPE_BUF_SIZE==256,"PIPE_BUF_SIZE"); _Static_assert(NO_OWNER==-1,"NO_OWNER");
_Static_assert(INVALID_PAGE==-1,"INVALID_PAGE");
_Static_assert(ALGO_FIFO==0&&ALGO_LRU==1&&ALGO_OPTIMAL==2&&ALGO_CLOCK==3&&ALGO_LRU_K==4,"enum order");
_Static_assert(sizeof(((Frame*)0)->access_history)/sizeof(long)==LRU_K_VALUE,"access_history size");
void contract_check_fn(void) {
  size_t s = offsetof(Frame,frame_id)+offsetof(Frame,page_id)+offsetof(Frame,pid_owner)+offsetof(Frame,first_loaded)
           + offsetof(Frame,last_used)+offsetof(Frame,ref_bit)+offsetof(Frame,access_history)
           + offsetof(FrameTable,frames)+offsetof(FrameTable,num_frames)+offsetof(FrameTable,clock_hand)
           + offsetof(FrameTable,tick)+offsetof(FrameTable,lock)+offsetof(FrameTable,slots)
           + offsetof(PageRequest,pid)+offsetof(PageRequest,page_num)+offsetof(PageRequest,timestamp)
           + offsetof(PageResponse,pid)+offsetof(PageResponse,page_num)+offsetof(PageResponse,fault)+offsetof(PageResponse,evicted_frame_id);
  void (*a1)(FrameTable*,int)=frame_table_init;
  void (*a2)(FrameTable*)=frame_table_destroy;
  int  (*a3)(FrameTable*)=frame_table_find_free;
  int  (*b1)(FrameTable*,AlgorithmType,PageRequest,const long*,int)=algo_select_victim;
  PageResponse (*b2)(FrameTable*,AlgorithmType,PageRequest)=algo_handle_request;
  int  (*m1)(const char*)=metrics_open;
  void (*m2)(AlgorithmType,int,int,int,int)=metrics_record;
  void (*m3)(void)=metrics_close;
  void (*s1)(FrameTable*)=sync_lock;  void (*s2)(FrameTable*)=sync_unlock;
  int  (*s3)(FrameTable*)=sync_acquire_slot; void (*s4)(FrameTable*)=sync_release_slot;
CEOF
if [ -f include/ipc.h ]; then cat <<'CEOF'
  int (*i1)(int[2],int[2])=ipc_create_pipes;
  int (*i2)(int,const PageRequest*)=ipc_send_request;  int (*i3)(int,PageRequest*)=ipc_recv_request;
  int (*i4)(int,const PageResponse*)=ipc_send_response; int (*i5)(int,PageResponse*)=ipc_recv_response;
  (void)i1;(void)i2;(void)i3;(void)i4;(void)i5;
CEOF
fi
if [ -f include/trace.h ]; then cat <<'CEOF'
  int (*t1)(const char*,long**,int*)=trace_load_from_file; int (*t2)(const char*,const char*)=trace_capture_strace;
  (void)t1;(void)t2;
CEOF
fi
cat <<'CEOF'
  (void)s;(void)a1;(void)a2;(void)a3;(void)b1;(void)b2;(void)m1;(void)m2;(void)m3;(void)s1;(void)s2;(void)s3;(void)s4;
}
CEOF
} > $LOGDIR/contract_check.c
if gcc -std=gnu11 -Wall -Wextra -Werror -Iinclude -c $LOGDIR/contract_check.c -o $LOGDIR/contract_check.o 2> $LOGDIR/contract_check.log; then
  ok "contract: constants, enum order, struct fields, every function signature compile exactly"
else
  bad "contract mismatch (see $LOGDIR/contract_check.log)" "fix the header/signature named in the error"; head -8 $LOGDIR/contract_check.log | sed 's/^/       /' | tee -a "$REPORT"
fi

# ------------------------------------------------------------------ 5. pitfall heuristics
log ""; log "=== 5. PITFALL HEURISTICS (static greps; evidence, not formal proof) ==="
TICKS=$(grep -h 'tick++\|++ *ft->tick\|ft->tick *+= *1' src/*.c 2>/dev/null | grep -v '^ *\*\|^ */[/*]' | wc -l)
[ "$TICKS" -eq 1 ] && ok "tick incremented in exactly one place (global, once per request)" || bad "tick increment found $TICKS times (expected 1)" "only algo_handle_request may do ft->tick++"
grep -q 'ft->clock_hand' src/algorithms.c && ok "clock_hand is a FrameTable field used via ft->" || bad "clock_hand not used via ft->" "keep clock_hand in FrameTable"
if [ -f src/sync.c ]; then
  L=$(grep -c 'pthread_mutex_lock' src/sync.c); U=$(grep -c 'pthread_mutex_unlock' src/sync.c)
  [ "$L" -ge 1 ] && [ "$L" -eq "$U" ] && ok "sync.c: $L lock / $U unlock call sites" || bad "sync.c lock/unlock count mismatch ($L/$U)" "wrap exactly one lock and one unlock"
  grep -q 'sem_wait' src/sync.c && grep -q 'sem_post' src/sync.c && ok "sync.c wraps sem_wait and sem_post" || bad "sync.c missing sem_wait/sem_post" "implement the slot wrappers"
fi
if [ -f src/manager.c ]; then
  grep -Eq 'waitpid|[^a-z_]wait\(' src/manager.c && ok "manager.c reaps children (wait/waitpid)" || bad "manager.c never calls wait/waitpid" "waitpid() every child to avoid zombies"
  grep -q 'close(' src/manager.c && ok "manager.c closes pipe ends" || bad "manager.c never calls close()" "close unused pipe ends after fork()"
fi
[ -f src/client.c ] && { grep -q 'close(' src/client.c && ok "client.c closes pipe ends" || bad "client.c never calls close()" "close unused pipe ends in the child"; }

# ------------------------------------------------------------------ 6. build
log ""; log "=== 6. BUILD (-Wall -Wextra, zero warnings required) ==="
make clean >/dev/null 2>&1
if make all > $LOGDIR/make.log 2>&1; then
  W=$(grep -c 'warning:' $LOGDIR/make.log)
  ok "make all succeeded"
  [ "$W" -eq 0 ] && ok "zero compiler warnings" || { bad "$W compiler warning(s)" "see $LOGDIR/make.log"; grep 'warning:' $LOGDIR/make.log | head -5 | sed 's/^/       /' | tee -a "$REPORT"; }
else
  bad "make all failed" "see $LOGDIR/make.log"; tail -15 $LOGDIR/make.log | sed 's/^/       /' | tee -a "$REPORT"
fi

# ------------------------------------------------------------------ 7. unit tests
log ""; log "=== 7. MEMBER 1 UNIT TESTS (hand-checkable algorithm results) ==="
if [ -x "./test_algorithms$EXE" ]; then
  ./test_algorithms$EXE > $LOGDIR/test_output.log 2>&1; RC=$?
  sed -n '/=== Summary ===/,$p' $LOGDIR/test_output.log | tee -a "$REPORT"
  [ $RC -eq 0 ] && grep -q 'ALL CHECKS PASSED' $LOGDIR/test_output.log && ok "test_algorithms: ALL CHECKS PASSED" || bad "test_algorithms failed (rc=$RC)" "see $LOGDIR/test_output.log"
  HDR='algorithm,num_frames,num_clients,total_requests,total_faults,hit_ratio'
  if [ "$(head -1 results/test_algorithms.csv 2>/dev/null)" = "$HDR" ]; then
    ok "CSV header matches contract exactly"
    awk -F, 'NR>1 { r=($4-$5)/$4; d=r-$6; if (d<0) d=-d; if (d>0.0006 || $1!~/^(FIFO|LRU|OPTIMAL|CLOCK|LRU_K)$/) bad=1 } END{exit bad}' results/test_algorithms.csv \
      && ok "CSV rows: valid algorithm names and hit_ratio = (requests-faults)/requests" || bad "CSV row invalid" "check metrics_record"
  else
    bad "CSV header wrong or file missing" "check metrics_open"
  fi
else
  bad "test_algorithms$EXE not built" "run make test"
fi

# ------------------------------------------------------------------ 7b. second-half unit tests
log ""; log "=== 7b. SECOND-HALF UNIT TESTS (sync, ipc, trace) ==="
if [ -f src/ipc.c ] && [ -f src/sync.c ] && [ -f src/trace.c ] && [ -f src/test_ipc_trace.c ]; then
  if make test-ipc > $LOGDIR/test_ipc.log 2>&1 && grep -q 'ALL IPC/TRACE CHECKS PASSED' $LOGDIR/test_ipc.log; then
    ok "test_ipc_trace: ALL IPC/TRACE CHECKS PASSED ($(grep -c ' PASS$' $LOGDIR/test_ipc.log) checks)"
  else
    bad "test_ipc_trace failed" "see $LOGDIR/test_ipc.log"; grep -E 'FAIL' $LOGDIR/test_ipc.log | head -5 | sed 's/^/       /' | tee -a "$REPORT"
  fi
else
  skip "second-half unit tests (ipc.c/sync.c/trace.c/test_ipc_trace.c not all present)"
fi

# ------------------------------------------------------------------ 8. integrated run
log ""; log "=== 8. INTEGRATED RUN (2, 5, 10 clients, plus 1 client for the Optimal proof) ==="
if [ "$FULL" -eq 1 ] && [ -x "./memmgr$EXE" ]; then
  if [ "$PLATFORM" = "windows-native" ]; then
    skip "memmgr uses fork(): run this check from WSL2"
  else
    for C in 1 2 5 10; do
      timeout 120 ./memmgr $C 8 all > $LOGDIR/memmgr_c$C.log 2>&1; RC=$?
      if   [ $RC -eq 0 ];   then ok "memmgr $C 8 all: exit 0 (no hang, no crash)"
      elif [ $RC -eq 124 ]; then bad "memmgr $C 8 all: HUNG (timeout 120s)" "an unclosed pipe end -> read() never sees EOF"
      else bad "memmgr $C 8 all: exit code $RC" "see $LOGDIR/memmgr_c$C.log"; fi
      CSV="results/results_c${C}_f8.csv"
      if [ -f "$CSV" ]; then
        awk -F, 'NR>1 { if ($4!=first && NR>2) bad=1; first=$4; if ($5>$4 || $5<0) bad=1; r=($4-$5)/$4; d=r-$6; if(d<0)d=-d; if(d>0.0006) bad=1; n++ } END{exit (bad||n<4)}' "$CSV" \
          && ok "  CSV $CSV: equal request totals, faults <= requests, hit_ratio consistent" || bad "  CSV $CSV inconsistent" "check manager.c/metrics.c"
        EXP=$((C * 2000))
        [ "$(awk -F, 'NR==2{print $4}' "$CSV")" = "$EXP" ] && ok "  every client's requests were served ($EXP)" || bad "  served request total != $EXP" "a client or handler lost requests"
      else bad "  missing $CSV" "memmgr did not write its results file"; fi
      if has pgrep; then
        LEFT=$(pgrep -x memmgr | wc -l)
        [ "$LEFT" -eq 0 ] && ok "  no leftover memmgr/zombie processes" || bad "  $LEFT leftover memmgr process(es)" "waitpid() every child"
      fi
    done
    # Belady's theorem: with one client, OPTIMAL can never fault more than any other algorithm.
    if [ -f results/results_c1_f8.csv ]; then
      awk -F, 'NR>1 { f[$1]=$5 } END { if (!("OPTIMAL" in f)) exit 2; for (a in f) if (f["OPTIMAL"] > f[a]) exit 1; exit 0 }' results/results_c1_f8.csv
      case $? in
        0) ok "OPTIMAL faults <= every other algorithm (Belady optimality holds on this run)";;
        2) bad "OPTIMAL row missing for the 1-client run" "manager must run OPTIMAL when clients == 1";;
        *) bad "an algorithm beat OPTIMAL: impossible, so a bug exists" "check algo_select_victim OPTIMAL / algo_set_future";;
      esac
    fi
    ./memmgr 99 > /dev/null 2>&1; [ $? -eq 2 ] && ok "bad arguments rejected with exit code 2" || bad "bad arguments not rejected" "parse_args"
  fi
else
  skip "integrated run (needs all 8 second-half files + built memmgr)"
fi

# ------------------------------------------------------------------ 9. sanitizers
log ""; log "=== 9. VALGRIND / THREAD SANITIZER ==="
if [ "$PLATFORM" = "wsl" ] || [ "$PLATFORM" = "linux" ]; then
  if has valgrind; then
    make test-valgrind > $LOGDIR/valgrind.log 2>&1 && ok "valgrind: test_algorithms has no leaks/errors" || { bad "valgrind reported problems" "see $LOGDIR/valgrind.log"; }
  else skip "valgrind not installed"; fi
  make test-tsan > $LOGDIR/tsan.log 2>&1; RC=$?
  if [ $RC -eq 0 ] && ! grep -q 'WARNING: ThreadSanitizer' $LOGDIR/tsan.log; then ok "ThreadSanitizer: test_algorithms clean"
  elif grep -q 'unexpected memory mapping' $LOGDIR/tsan.log; then bad "TSan cannot start on this kernel (ASLR entropy)" "sudo sysctl vm.mmap_rnd_bits=28   (then re-run)"
  else bad "ThreadSanitizer reported problems" "see $LOGDIR/tsan.log"; fi
  if [ "$FULL" -eq 1 ]; then
    if make tsan > $LOGDIR/tsan_full_build.log 2>&1; then
      MEMMGR_SYNTH_LEN=400 timeout 300 ./memmgr_tsan 5 8 all > $LOGDIR/tsan_full.log 2>&1; RC=$?
      if grep -q 'unexpected memory mapping' $LOGDIR/tsan_full.log; then bad "TSan cannot start (ASLR entropy)" "sudo sysctl vm.mmap_rnd_bits=28"
      elif [ $RC -eq 0 ] && ! grep -q 'WARNING: ThreadSanitizer' $LOGDIR/tsan_full.log; then ok "ThreadSanitizer: memmgr with 5 clients - no data races"
      else bad "ThreadSanitizer problem in memmgr (exit $RC)" "see $LOGDIR/tsan_full.log"; fi
    else bad "memmgr_tsan failed to build" "see $LOGDIR/tsan_full_build.log"; fi
    if make asan > $LOGDIR/asan_build.log 2>&1; then
      MEMMGR_SYNTH_LEN=300 timeout 300 ./memmgr_asan 10 8 all > $LOGDIR/asan.log 2>&1; RC=$?
      if [ $RC -eq 0 ] && ! grep -qE 'ERROR: (Address|Leak)Sanitizer|runtime error' $LOGDIR/asan.log; then ok "ASan+UBSan+LeakSanitizer: memmgr with 10 clients - clean"
      else bad "ASan/UBSan problem in memmgr (exit $RC)" "see $LOGDIR/asan.log"; fi
    else bad "memmgr_asan failed to build" "see $LOGDIR/asan_build.log"; fi
    if has valgrind; then
      MEMMGR_SYNTH_LEN=200 make valgrind ARGS="3 8 all" > $LOGDIR/valgrind_full.log 2>&1 \
        && ok "valgrind --leak-check=full --trace-children=yes: memmgr clean" || bad "valgrind reported problems in memmgr" "see $LOGDIR/valgrind_full.log"
    fi
  fi
else
  skip "valgrind/TSan unavailable on native Windows - use WSL2"
fi

# ------------------------------------------------------------------ 10. proof
log ""; log "=== 10. FILE FINGERPRINTS (proves which code was checked) ==="
if has sha256sum; then
  sha256sum include/*.h src/*.c Makefile 2>/dev/null | awk '{printf "%s  %s\n", substr($1,1,16), $2}' | tee -a "$REPORT"
fi
log ""; log "=== SUMMARY: $PASS passed, $FAIL failed, $SKIP skipped ==="
log "report saved to $REPORT"
[ "$FAIL" -eq 0 ] && { log "RESULT: HEALTHY"; exit 0; } || { log "RESULT: FIX THE [FAIL] ITEMS ABOVE"; exit 1; }
