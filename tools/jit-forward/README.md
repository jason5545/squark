# jit-forward

Three x86-64 test programs for how the emulator (FEX) handles code a JIT engine is still writing. Build with `build.sh`
(llvm-mingw), run with `tools/hadron/run.sh` under a runtime. All three put their code into a 1 GB read-write-execute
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
