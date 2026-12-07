// test_CPostEffects_SpeedFX_diff.cpp -- phase 1 of
// docs/specs/2026-08-07-differential-verification-design.md.
//
// A SEPARATE FILE from upstream's test_CPostEffects.cpp, deliberately. That
// file already holds 7 working tests (IsVisionFXActive, the Script*Switch
// family) and none of them covers SpeedFX -- exactly as the spec found when it
// surveyed the 535-file suite. Adding ours here rather than editing theirs
// means an upstream update cannot silently drop our test, and our mistake
// cannot break their seven.
//
// build-tests.sh globs /src/headless_stubs/tests/test_*.cpp, so this filename
// is picked up automatically.
//
// ONE test, by hand, answering the only question that matters right now:
// does a `matched` verdict survive contact with the original?
//
// The gate this project runs is compile + hook_ok + signature_ok. None of
// those looks at behaviour. Run 7 passed all three with a body of
// `return train;`, upstream issue #1247 passes them with an inverted `!`, and
// runs C4 and C5 passed them on 0x421440 while performing NONE of the two flag
// writes the original performs. `matched` currently means "the address appears
// in the DLL", not "it does what the original did".
//
// WHY THIS FUNCTION
//
// CPostEffects::SpeedFX (0x7030A0) is the spec's chosen first target:
//   - static, float in, void out -- no world objects, no spawned entities, so
//     it is testable at game state 9 (IDLE) with nothing else set up;
//   - upstream's own version is still `plugin::Call<0x7030A0, float>(speed)`,
//     a passthrough, so there is no competing implementation to confuse the
//     comparison -- the original machine code is the only reference;
//   - our candidate is substantive, and every symbol in it was verified real.
//
// WHY A VOID RETURN IS THE HARDER SHAPE
//
// With a return value you compare the value. Here the function's whole effect
// is mutating two globals, so the comparison is on those -- and the test is
// only as good as the set of globals we think to snapshot. Get that set wrong
// and it passes vacuously, which is the same failure mode as hook_ok.
//
// The globals also ACCUMULATE across calls in the general case, so the state
// must be restored between the original and the candidate. Without that, the
// second call starts from the first's output and the comparison is meaningless.
//
// PREREQUISITE -- WITHOUT THIS THE TEST IS VACUOUS
//
// Upstream's PostEffects.cpp still reads:
//
//     void CPostEffects::SpeedFX(float speed) {
//         plugin::Call<0x7030A0, float>(speed);   // calls the ORIGINAL
//     }
//
// so out of the box BOTH sides of this comparison run the original machine
// code and the test passes while proving nothing. Our candidate must be
// spliced into the tree first, and its install line must drop
// `{ .reversed = false }` so the hook is actually installed:
//
//     RH_ScopedInstall(SpeedFX, 0x7030A0);
//
// Check before trusting a green run: if EXPECT_EQ passes on every input on the
// FIRST attempt, confirm the candidate is really in the built .asi rather than
// assuming. Two passthroughs agree perfectly.
//
// WHAT A PASS AND A FAILURE EACH MEAN
//
//   pass -> the two agree on the inputs tried. Not proof of equivalence:
//           behavioural agreement on a sample, which is the achievable
//           standard here (matching the original's exact 2004 MSVC output is
//           out of reach -- nobody has that toolchain pinned).
//   fail -> a `matched` function is behaviourally wrong, and 20+ runs of work
//           are reframed. That is the more valuable outcome of the two.

#include "StdInc.h"
#include "TestFramework.h"
#include "PostEffects.h"

namespace {

// The globals SpeedFX writes. Chosen by reading the candidate AND the
// disassembly at 0x7030A0 rather than the candidate alone -- trusting the
// candidate to tell us what it mutates would make the test agree with the code
// it is supposed to be checking.
struct SpeedFXState {
    float colour1;
    float colour2;
};

SpeedFXState Capture() {
    return { CPostEffects::m_colour1Multiplier, CPostEffects::m_colour2Multiplier };
}

void Restore(const SpeedFXState& s) {
    CPostEffects::m_colour1Multiplier = s.colour1;
    CPostEffects::m_colour2Multiplier = s.colour2;
}

} // namespace

GAME_DIFF_TEST(CPostEffects, SpeedFX) {
    // The guard flags matter: SpeedFX early-returns on any of them, so leaving
    // them at whatever the running game happens to have would let the test
    // pass by comparing two no-ops. Force the path that actually does work.
    const bool savedDisableAll = CPostEffects::m_bDisableAllPostEffect;
    const bool savedSpeedFX    = CPostEffects::m_bSpeedFX;
    const bool savedInCutscene = CPostEffects::m_bInCutscene;

    CPostEffects::m_bDisableAllPostEffect = false;
    CPostEffects::m_bSpeedFX              = true;
    CPostEffects::m_bInCutscene           = false;

    // The sweep MUST straddle the cap, and the numbers say where that is.
    //
    //     screenExtraMult = SCREEN_EXTRA_MULT_BASE_MULT + speed * CHANGE_RATE
    //                     = 1.0 + speed * 0.0005
    //     capped at SCREEN_EXTRA_MULT_BASE_CAP = 0.35
    //
    // Since the base is 1.0 and the cap is 0.35, EVERY non-negative speed --
    // and every small negative one -- is already above the cap. The uncapped
    // branch only runs when 1.0 + speed*0.0005 <= 0.35, i.e. speed <= -1300.
    //
    // The first version of this test used { 0, 1, 10, 100, 700, 1000, -50 }.
    // All seven land in the capped branch, so it would have compared the
    // constant 0.35 against itself seven times and passed -- a vacuous pass,
    // which is precisely the failure this whole exercise exists to eliminate.
    // Caught by computing the arithmetic against the real StaticRef values
    // rather than eyeballing the candidate.
    //
    // Note the constants are StaticRefs read from the running game, so the
    // comments in PostEffects.h (1.0f / 0.0005f / 0.35f) are documentation of
    // the retail values, not compile-time guarantees. The boundary cases below
    // are chosen well clear of -1300 so a small difference cannot silently
    // move every input to one side.
    const float inputs[] = {
        // capped branch
        0.0f, 1.0f, 100.0f, 1000.0f,
        // at/near the boundary (1.0 + -1300*0.0005 == 0.35 exactly)
        -1300.0f, -1299.0f, -1301.0f,
        // uncapped branch -- the one the original sweep never reached
        -1400.0f, -2000.0f, -5000.0f,
    };

    const SpeedFXState entry = Capture();

    for (float speed : inputs) {
        // ORIGINAL: hook disabled inside the braces, restored on scope exit
        // even if the call throws -- which matters because a hook left
        // disabled would silently make every later test compare the original
        // against itself and pass vacuously.
        Restore(entry);
        {
            // "Global/", not "Game/". PostEffects.cpp opens with
            // RH_ScopedCategoryGlobal(), so that is the category the hook is
            // registered under -- verified in the tree, not inferred from our
            // own candidate, which writes RH_ScopedCategory("Game") and would
            // have sent this test looking for a path that does not exist.
            //
            // A wrong path is not a silent failure: HookDisableGuard records
            // "hook not found" and the test fails loudly. That is the design
            // working, but it would waste a run.
            HookDisableGuard guard("Global/CPostEffects/SpeedFX");
            CPostEffects::SpeedFX(speed);
        }
        const SpeedFXState orig = Capture();

        // CANDIDATE: same starting state, same input.
        Restore(entry);
        CPostEffects::SpeedFX(speed);
        const SpeedFXState rev = Capture();

        EXPECT_EQ(orig.colour1, rev.colour1);
        EXPECT_EQ(orig.colour2, rev.colour2);
    }

    // Leave the world as we found it. 2,947 tests share one game process, so a
    // test that mutates global state and does not restore it contaminates
    // every test that runs after it -- and the resulting failure would be
    // attributed to whichever test happened to run next.
    Restore(entry);
    CPostEffects::m_bDisableAllPostEffect = savedDisableAll;
    CPostEffects::m_bSpeedFX              = savedSpeedFX;
    CPostEffects::m_bInCutscene           = savedInCutscene;
}
