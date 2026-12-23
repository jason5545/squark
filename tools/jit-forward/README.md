# jit-forward

Two x86-64 test programs for how the emulator (FEX) handles code a JIT engine is still writing. Build with `build.sh`
(llvm-mingw), run with `tools/hadron/run.sh` under a runtime. Both put their code into a 1 GB read-write-execute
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
