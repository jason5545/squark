# jit-forward

x86-64 test programs for how the emulator (FEX) handles code a JIT engine is still writing. Build with `build.sh`
(llvm-mingw), run with `tools/hadron/run.sh` under a runtime. They put their code into a 1 GB read-write-execute
reservation, which is what FEX takes for a JIT engine's code pool.

**`jitforward.exe [sites=1300] [bytes=260] [rounds=3] [steady=4000] [stubs=1]`**: the first run of a large new function in
which every inline cache rewrites its own code and returns, as JavaScriptCore's baseline code does in the simulator's
Coherent GT. Prints the first and second run and the settled speed, and checks the function's result every time.

| Apple M5 Max, 354 KB, 1,300 sites | first run | second | settled (median) |
|---|---|---|---|
| FEX with 0050 | 3,248 ms | 37.7 ms | 8.7 us |
| and 0051 | 1,974 ms | 21.6 ms | 8.6 us |
| and 0052, 0053 | 75 ms | 18.6 ms | 6.3 us |

**`jitstress.exe [seconds=20] [threads=6] [sites=600]`**: threads run a function without a pause while another one keeps
rewriting its constants, in bursts and with pauses. A run that started after a write returned has to see it. Before
FEX 0053 nearly every run failed that with four readers (one reader never did), after it none of 113 million did.
Run it after any change to how FEX invalidates, links or protects translated code; `SQUARK_FEX_JITPOOL_QUIET_MS=5` makes
0052 settle pages all the time.

**Mind the prefix**: Wine loads FEX from the prefix's `system32`, so a prefix made under one runtime keeps testing that
runtime's FEX.

**`icaba.exe`**: a JavaScriptCore-like inline cache over 32 4 KB pages of a 1 GB pool: 256 sites each check a type, call a C
`miss(i)` on mismatch (which rewrites the type immediate, the load displacement and the branch target), then load a field
and store it to `out[]`. Values are distinct per site and field, and every step checks all 256 outputs and the exact miss
count. A cycle starts unlinked and runs A (256 misses), A (0), B with another object without rewriting code (256, this is
the stale-exit window), B (0), back to A (256), A (0), rewrites A->B->A without executing (0), writes the same bytes again
(0), waits for 0052 settle (default 1150 ms; `ICABA_WAIT_MS`) while compiling small functions, runs A twice, then switches
B/A after settle. T1 writes new six-byte functions into holes in the same 4 KB pages (`ICABA_T1=0` off, `ICABA_T1CALL=1`
also executes a new function in a separate scratch area). `ICABA_SPIN` adds random delay in `miss` before the writes.

With the simulator recipe (`HB_FEX_MAPJIT=1 HB_FEX_SMC_RETIRE=1 HB_FEX_SMC_SKIP_SAME=1 HB_FEX_SMC_HOT_MAXINST=64
HB_FEX_VM_FASTPATH=1 HB_FEX_SMC_DEFER_CALLRET=1`): installed FEX 0053 (`bbe189ad`) passes default, `SQUARK_FEX_JITPOOL_COLD=0`,
`QUIET_MS=5`, `QUIET_MS=600000`, T1 off, 50 cycles with `ICABA_WAIT_MS=0 ICABA_CYCLES=50` (64,000 misses). FEX 0050
(`23adfb51`) also passes all steps but is much slower. With `FEX_PROFILESTATS=1`, one `-O1` run showed
`SMCBlocksReinstated=756`, `SMCRetiredMisses=7675`, `SMCStoresUnchanged=12959`, `JITCount=2326`. Negative control
`SQUARK_FEX_STALE_EXIT=0 ICABA_SPIN=20000` fails `firstB`/`settledB`; 50 cycles caught 24 bad outputs in 64,000 misses,
while one long-spin run can pass, so treat it as a probabilistic sensitivity check.

**`shortunit.exe`** (2026-12-26): boundary test for 0052 short units. One generated function per page
of a 1 GB RWX pool; reads `SQUARK_FEX_JITPOOL_COLD_INST` (default 128), prepends NOPs so the unit
limit cuts around flag setters and consumers (`cmp`/`test`/`add`/`sub` with `setcc`, `cmovcc`,
`jcc`, `adc`/`sbb`), `ucomisd` with `setcc`/`jcc`, direct and indirect calls, a function spanning a
branch to a slow path three pages ahead (data write retires it, re-execution reinstates, then code
bytes are rewritten and restored), and an all-GPR/XMM state-preservation sweep across every
instruction. Each case checks its own expected result. It prints `RESULT PASS/FAIL`; run it with
`SQUARK_FEX_JITPOOL_COLD=0` as the reference. A deliberately broken FEX that stores zero instead
of NZCV in `SpillStaticRegs` fails 40 flag checks at `COLD_INST=8` while COLD=0 passes, so the
cut-point checks do detect lost flags. With 0077/0078 in Wine, `SHORTUNIT_READ6=1` reads address 6
after the tests so the `squark-first:` event list shows the tests' own cold-compile events.

**`coldreplay.exe`** (2026-12-26): time-limited replay of the 12/26 13:25 world-map crash order for FEX 0052/0053/0047.
Each cycle uses a fresh outer and inner 4 KB page of a 1 GB RWX pool. On the outer page `O` has a mutable `mov r8d,imm32`,
calls inner `I` and its call return point `Ro` is a live entry (a `prime_Ro` stub jumps to `Ro`), so `O`'s cold short unit
joins `Ro` at the call; `S` and `C` (the latter with a mutable immediate) and a new entry `N` are separately compiled on
the same page. On the inner page `I` is `fill` NOPs, `add rcx,0x50; call helper`; the call return `Ri` is a live entry
(a `prime_Ri` stub jumps to `Ri`), so `I` joins `Ri`; `Ri` is `add rax,7; ret` and `helper` is `mov rax,rcx; add
rax,0x1000; ret`. The driver writes `O`'s and `C`'s immediates: a write fault retires the outer page. Re-entry then
mixes reinstatement and cold compiles (`S` reinstated, `C` cold-compiled, `prime_Ro`/`Ro` reinstated, `O` cold-compiled
and joining live `Ro` again, `N` cold-compiled) and calls the same `I`/`Ri`/`helper` translation again with another
parameter. Every step checks its expected value and the run stops at the first failure. The fill counts (21 values at
`fill` = 0, 8, 24, 64, 96, 118, 120, 122-136, 160, 255; `call` is instruction `fill+2`) sweep the default 128-instruction
short-unit boundary around `add rcx`/`call helper`. Env: `REPLAY_SECONDS` (30), `REPLAY_MAX_CYCLES` / `REPLAY_ONLY_CYCLES`
(0 = until time or pages), `REPLAY_VERBOSE=1`, `REPLAY_READ6=1` (read address 6 after the summary so Wine 0078 prints
FEX's recent events). With the simulator recipe (including `HB_FEX_SMC_DEFER_CALLRET=1`) and the installed 0078 runtime
(ntdll `794a36a4…`, xtajit64 `87d2e6ae…`), 9 runs of 65,536 cycles each (131,072 pages, 4.5-4.9 s; 5 default, 2
`SQUARK_FEX_JITPOOL_COLD=0`, 2 `QUIET_MS=5`) passed: 589,824 cycles, 5,898,240 checks, 0 failures. One `REPLAY_ONLY_CYCLES=1
REPLAY_READ6=1` run showed the order in `squark-first:` events: cold-compile `prime_Ro`, `Ro`, `prime_Ri`, `Ri`, `I`,
`helper`, `S`, `C`, `O`; write + retire the outer page; reinstate `S`; cold-compile `C`; reinstate `prime_Ro`/`Ro`;
cold-compile `O`; cold-compile `N` (`status=checked blocks=181 hashed=181 mismatches=0`).

**`coldreplay2.exe`** (2026-12-26): v2 of coldreplay with the five shapes requested after the first replay passed.
Each cycle's variant is (cycle % 252): fill (same 21 values), Ri live entry or decoded inside I's unit (after `prime_Ri`
is called or not), helper write mode (0 none; 1 writes O's pre-call `mov r8d,imm32` to 2; 2 writes Ro's post-return
`add rax,imm32` to 0x300 while helper runs inside O and I frames); slow mode 0/1 writes only the neighbour page of P's
slow path (`test ecx,1; jnz slow`, slow path `mov rax,rcx; add rax,0x2222; ret` on the next page) with a data byte or
the slow immediate 0x2223. A separate outer-page chain F pushes RBX/RSI/RDI/R12/R13, stores RCX in a stack slot, sets
them and does `cmp rcx,rdx` after 13 instructions and 4 NOPs, then falls through to live entry L (primed by `prime_L`);
L does `setl al`, sums the callee-saved registers, the stack slot and the 0/1 flag, restores and returns. After the main
loop the last 64 cycles' pages (outer/inner/neighbour) are retained, waited for `SQUARK_FEX_JITPOOL_QUIET_MS` (default
1000 ms) plus 100 ms and churned with fresh compiles (`REPLAY_CHURN_MS`, default 1500 ms), then S/C/I/N/O/F/P are
re-run on them with fresh parameters. Env also has `REPLAY_CHURN_MS`. With the simulator recipe and the installed 0078
runtime: the adviser's fixed matrix (`COLD_INST` 4, 8, 16, 128 and `COLD=0`, 4096 cycles each, 71,530 checks each)
passed, 357,650 checks; a 64-cycle default run with the settle pass passed (1,642 checks; `QUIET_MS=5` diagnostic
showed `settle` events and `status=checked blocks=954 hashed=954 mismatches=0`). On v1: `COLD_INST=1..8` with 2,100
cycles each passed (168,000 checks); `SQUARK_FEX_TEST_SKIP_INVALIDATE=1` failed as intended (3 checks at `c_recold`,
`o_post`, `o_post2`, in v1 and v2); `FEX_PROFILESTATS=1` with 2,100 cycles showed `AccumulatedJITInstructions`
310,433 with `SQUARK_FEX_JITPOOL_JOIN=1` and 333,333 with `JOIN=0` (compiles 26,271 vs 28,471), confirming the joined
return path runs. Records: `squark-private/records/logs/notproton-log.md` 26.03.
