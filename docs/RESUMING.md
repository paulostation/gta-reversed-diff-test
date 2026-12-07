# Resuming the differential-test work from another machine

Everything needed to continue is in this repository or reachable from any box
with the ssh agent forwarded. Nothing load-bearing lives only in a chat log.

## What this work is

Validating [gta-reversed](https://github.com/gta-reversed/gta-reversed)
reimplementations by running them **against the original 2004 machine code in
the same process** and comparing observable behaviour. A reimplementation that
compiles, hooks, and matches the signature can still be wrong; this harness is
what tells the difference. Method of record: ADRs 0001-0006 in the
`gta-reversed-harness` repo (Gitea, `paulao/gta-reversed-harness`).

The core discipline is ADR 0002's **vacuous-pass doctrine**: a green result
means nothing unless the test can show it exercised the code under test. Every
diff test here carries `EXPECT_GT` coverage guards and a `RECORD_INFO` census
for that reason, and two tests are deliberately left RED rather than relaxed.

## Where the tree lives

**Not on the devbox.** The real tree is on **CT 103** (`gta-difftest`, an LXC on
Proxmox `100.64.7.8`) at `/opt/difftest/gta-reversed-diff-test/`, with the game
data and a save at `GTASAsf1.b`. The devbox has only text-only copies.

Reach it — the on-disk key alone is rejected, the forwarded agent is what
authenticates:

```sh
export SSH_AUTH_SOCK=$(find /tmp -maxdepth 2 -type s -name 'agent.*' | head -1)
ssh -o BatchMode=yes proxmox 'pct exec 103 -- bash -lc "cd /opt/difftest/gta-reversed-diff-test && ..."'
```

Layout: outer repo (this one) with a nested `gta-reversed/` checkout of upstream
(gitignored by the outer). Wine logs land in `/tmp/wine-logs/` inside the CT.

## Build and run

```sh
# Full build: revision + Audio/hardware->Hardware rename + 12 ordered patches.
# Needed after any change under gta-reversed/source. ~110-130s.
./scripts/docker-build.sh build

# Fast path: recompile/relink tests only. Refuses to run if the build tree was
# built from a different revision (see build-tests.sh for why that guard exists).
./scripts/docker-build.sh build-tests

# Batched run -- many tests, ONE game boot.
/tmp/batch_iter.sh "" 900 600        # models, timeout, warmup frames
```

`scripts/batch_iter.sh` is the committed copy of that runner.

### Three things that will cost you a day if you don't know them

1. **`printf` does not reach `game_test_results.txt`.** Read verdicts from the
   `PASS`/`FAIL` assertion line and `STATUS=`. Use `RECORD_INFO(...)` for
   diagnostics — it emits an `INFO` line per test, including on passing runs.

2. **An over-broad `GAME_TEST_REQUEST_MODELS` starves the run.** A 74-model list
   spent the entire 500s timeout streaming and the tests never executed at all;
   the results file contained only the request line. Request what the batch
   actually needs. The 17-model cop set with `warmup=600 timeout=900` works.

3. **The unity build defeats anonymous namespaces.** `test_*.cpp` are
   concatenated into one TU, so a file-local `kHookPath` or `WantedSaver` in
   `namespace {}` collides across test files (C2374/C2086). Suffix every
   file-local symbol with the function under test.

Also: tests run inside `SuspendOtherThreads`, which parks `CdStreamThread`, so
any streaming call from a test deadlocks. Models are requested during WARMUP
(`RequestTestModels` in `game_tests.cpp`), where the frame loop pumps the
streamer.

## Current state

**Validated faithful** (original and reversed agree, with coverage proven):

| Function | Addr | Evidence |
|---|---|---|
| `CCarCtrl::GetNewVehicleDependingOnCarModel` | 0x421440 | PASS, 34 assertions; the `bOnSideStand` write (PR #1) |
| `CCarCtrl::ChoosePoliceCarModel` | 0x421980 | PASS, 9605 assertions; `nondefault=4280 enforcer=1080 fbi=1600 army=1600` |
| `CCarCtrl::ChooseCarModelToLoad` | 0x421900 | PASS, 2180 assertions; `realmodel=2176 sentinel=0 distinct=64` |
| `CStreaming::GetDefaultCopModel` | 0x407C00 | PASS; `compared=5 mismatch=0 distinct=5` |

**Open finding — `CStreaming::GetDefaultCopCarModel` @ 0x407C50 diverges.**
Reproduced byte-for-byte across two runs:

```
MISMATCH level=0 bike=1 ignore=0 orig=599 rev=523
MISMATCH level=1 bike=1 ignore=0 orig=596 rev=523
MISMATCH level=2 bike=1 ignore=0 orig=597 rev=523
MISMATCH level=3 bike=1 ignore=0 orig=598 rev=523
```

The reversed code returns 523 (`MODEL_COPBIKE`) where the original returns each
level's cop car. 4 of 4 bike-arm cases diverge, the other 16 agree. Neither side
draws from the RNG, and models 523 + 284 were confirmed streamed, so the state
was legitimate rather than invented by the test.

Layout fact for whoever fixes it: `ms_DefaultCopBikeModel` (0x8A5A9C) **is**
element 4 of `ms_aDefaultCopCarModel` (0x8A5A8C, 5x int32), and
`ms_DefaultCopBikerModel` (0x8A5AB0) **is** element 4 of `ms_aDefaultCopModel`
(0x8A5AA0) — aliased, not separate globals, as `Streaming.h`'s own comment says.
The fallback loop's `ignoreLvpd1Model ? 3 : 4` bound is what decides whether
that shared slot is in range. The test establishes *that* they differ and where;
naming the cause needs the disassembly at 0x407C50.

**Two tests are RED on purpose. Do not relax them.**

- `CStreaming/Diff_GetDefaultCopCarModel_Diff` — red because of the bug above.
  Relaxing the assertion discards the only evidence it exists.
- `CPopulation/Diff_PickGangCar_Diff` — red on its own vacuity guard
  (`compared=640 mismatch=0 realmodel=0`). `m_LoadedGangCars` is filled by
  gameplay, not `RequestModel`, so both sides agreed an empty pool is empty.
  Without the guard that reads as a 640-assertion pass. Making it green requires
  loading gang vehicles, not lowering the bar.

**Not testable, and why** — `CPopulation::PickRiotRoadBlockCar` @ 0x6144B0 walks
gangs as `baseIdx + i` without reducing modulo `TOTAL_GANGS` against a 10-entry
array, and `PickGangCar` *calls* `PickRandomCar()` on the element rather than
reading it, so an out-of-range index invokes a method on whatever follows the
array ("EXCEPTION during test execution"). `baseIdx` is drawn inside the
function, so a caller cannot constrain it — there is no way to exercise the
comparison without also running the out-of-range walk. Tested `PickGangCar`
directly instead.

**Three pre-existing tests are vacuous** and still green in the suite:
`CCarCtrl/ChoosePoliceCarModel`, `CCarCtrl/ChoosePoliceCarModel_AllLevels`
(test_CCarCtrl.cpp) and `CCarCtrl2/ChoosePoliceCarModel_Extended`
(test_CCarCtrl2.cpp). All three sweep the function's *argument*, which is
`ignoreLvpd1Model` — a flag. Their loop variables call it `level` and `city`; it
is neither. None writes `m_nWantedLevel`, so the SWAT/FBI/army arms are
unreachable and they only ever compare the `GetDefaultCopCarModel` fallthrough
against itself. They also never seed the RNG. Left alone because they are
upstream's files; fixing them is a separate decision.

## Writing the next diff test

Pattern to copy: `headless_stubs/tests/test_CCarCtrl_ChoosePoliceCarModel_diff.cpp`.

1. Pick a function where the static gate is weak — a bare scalar return, or
   branch topology a signature check cannot see. One-line delegations are poor
   candidates.
2. Separate file, `test_*_diff.cpp` (globbed by build-tests.sh). Suffix every
   file-local symbol with the function name (unity build).
3. `GAME_DIFF_TEST(Class, Name)`; wrap the original call in
   `HookDisableGuard("Global/Class/Function")`. Hook paths come from
   `RH_ScopedCategoryGlobal()` + `RH_ScopedInstall` in the upstream source.
4. If the function draws randomness, `SeedBothRng(seed)` before **each** half —
   the exe has its own CRT rand state at 0x821B1E. And **spread seeds** by a
   large odd stride rather than 1,2,3,…: correlated first draws from
   consecutive seeds hid an entire branch in the police test (`enforcer=0` over
   576 calls; the stride took it to 1080/9600).
5. Add coverage guards that fail if the interesting path never ran, and a
   `RECORD_INFO` census so a green carries its own evidence.

## Published branches (fork: `paulostation/gta-reversed-diff-test`)

- `feat/streaming-pump-and-bike-diff-test` — WARMUP streamer pump + the
  `bOnSideStand` test. The pump is a genuine bug fix: on-demand
  `RequestModel(vehicle)` was never serviced headless, so requested models sat
  requested-but-unloaded forever.
- `feat/police-car-model-diff-test` — ChoosePoliceCarModel, ChooseCarModelToLoad,
  the cop-model lookups, `RECORD_INFO`, and the `HookDisableGuard`
  unhook-verification fix.
- `feat/harness-infrastructure` — the build/run scripts that previously existed
  only on CT 103.

Upstream is `j0y/gta-reversed-diff-test`; the streamer pump is worth a PR there.
