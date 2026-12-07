// world_sampler.cpp -- per-frame world-state sampling for the headless harness.
//
// WHAT THIS IS FOR
//
// Everything else in this harness compares ONE function call against the
// original and asserts equality. That catches a wrong return value; it says
// nothing about whether the world EVOLVES the same way over time. A reversal
// bug in physics, AI or streaming shows up as trajectories diverging over
// hundreds of frames, not as a single wrong scalar.
//
// So: sample the live world every N frames and write a trace. Two traces from
// two builds can then be diffed offline.
//
// WHY NOT test_SinLUT_Divergence.cpp
//
// That file already measures drift, but it SIMULATES driving in a pure loop
// (SimulateDriving) with hand-rolled matrix maths. It never reads the running
// game. This reads the actual world: real entities, real physics, real
// streaming. Different instrument, complementary purpose.
//
// AND ITS WARNING APPLIES HERE, LOUDLY
//
// That test's own failure message asks the question this sampler must answer
// honestly:
//
//     "5000 frames (~100s): pos drift=0.0063 game units (0.01 meters).
//      Can you tell if this is a reversal bug or sin table drift?"
//
// 252 of 256 sin-LUT entries differ by ~5e-6 between the original and our
// build, and that compounds. A trace diff is therefore NOT a bug detector on
// its own -- it is a measurement whose noise floor must be established first,
// by diffing two traces from the SAME build. Anything below that floor is
// arithmetic, not a defect.
//
// OUTPUT
//
// CSV to C:\world_trace.csv (Wine maps this into the prefix). One row per
// sampled frame per entity, plus a player row:
//
//   frame,kind,idx,model,x,y,z,vx,vy,vz,heading
//
// kind=census reuses x,y as counts: x=live vehicles, y=live peds.
//
// Controlled by env:
//   WORLD_SAMPLE_ENABLE=1        -- off unless set; costs nothing when unset
//   WORLD_SAMPLE_EVERY=<n>       -- sample every n frames (default 10)
//   WORLD_SAMPLE_MAX_FRAMES=<n>  -- stop after n samples (default 2000)

#include "StdInc.h"

namespace {

bool  s_checked   = false;
bool  s_enabled   = false;
int   s_every     = 10;
int   s_maxSamples= 2000;
int   s_frame     = 0;
int   s_samples   = 0;
FILE* s_out       = nullptr;

void OpenTrace() {
    s_out = fopen("C:\\world_trace.csv", "w");
    if (s_out) {
        fprintf(s_out, "frame,kind,idx,model,x,y,z,vx,vy,vz,heading\n");
        fflush(s_out);
    }
}

// Heading from the forward vector, so a rotation shows up as a scalar that is
// easy to diff. atan2 is stable here; the matrix itself would need 9 columns.
float HeadingOf(const CVector& fwd) {
    return std::atan2(fwd.y, fwd.x);
}

} // namespace

// Called once per frame from SoakTestOnFrame (Render2dStuff hook).
void WorldSamplerOnFrame() {
    if (!s_checked) {
        s_checked = true;
        s_enabled = getenv("WORLD_SAMPLE_ENABLE") != nullptr;
        if (const char* e = getenv("WORLD_SAMPLE_EVERY")) {
            const int v = atoi(e);
            if (v > 0) s_every = v;
        }
        if (const char* m = getenv("WORLD_SAMPLE_MAX_FRAMES")) {
            const int v = atoi(m);
            if (v > 0) s_maxSamples = v;
        }
        if (s_enabled) {
            OpenTrace();
        }
    }
    if (!s_enabled || !s_out) {
        return;
    }

    s_frame++;
    if (s_frame % s_every != 0) {
        return;
    }
    if (s_samples >= s_maxSamples) {
        return;   // bounded: a 20-minute run must not fill the disk
    }
    s_samples++;

    // --- player ---
    // FindPlayerPed can return null before the player exists; the sampler must
    // survive that rather than take the game down with it.
    if (auto* ped = FindPlayerPed()) {
        const CVector  p = ped->GetPosition();
        const CVector& v = ped->GetMoveSpeed();
        fprintf(s_out, "%d,player,0,%u,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",
                s_frame, ped->GetModelIndex(),
                p.x, p.y, p.z, v.x, v.y, v.z,
                HeadingOf(ped->GetForward()));
    }

    // --- every live vehicle ---
    // GetAllValidWithIndex, not GetAllValid: the POOL SLOT is what makes two
    // traces alignable entity-by-entity. A running counter would renumber
    // everything the moment one vehicle spawns or despawns earlier in the
    // pool, turning a one-entity difference into a whole-file diff.
    int nVeh = 0;
    for (auto&& [slot, veh] : GetVehiclePool()->GetAllValidWithIndex()) {
        const CVector  p = veh.GetPosition();
        const CVector& v = veh.GetMoveSpeed();
        fprintf(s_out, "%d,veh,%d,%u,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",
                s_frame, (int)slot, veh.GetModelIndex(),
                p.x, p.y, p.z, v.x, v.y, v.z,
                HeadingOf(veh.GetForward()));
        nVeh++;
    }

    // --- every live ped ---
    // The opening scene has peds but no vehicles, so these are the only
    // entities that could move here.
    int nPed = 0;
    for (auto&& [slot, ped] : GetPedPool()->GetAllValidWithIndex()) {
        const CVector  p = ped.GetPosition();
        const CVector& v = ped.GetMoveSpeed();
        fprintf(s_out, "%d,ped,%d,%u,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",
                s_frame, (int)slot, ped.GetModelIndex(),
                p.x, p.y, p.z, v.x, v.y, v.z,
                HeadingOf(ped.GetForward()));
        nPed++;
    }

    // --- census ---
    // Emitted every sample so that "no vehicles" is a RECORDED FACT rather than
    // an absence of rows. The first version of this file produced zero vehicle
    // rows and there was no way, from the trace alone, to tell an empty pool
    // from a broken iterator. One row settles it.
    fprintf(s_out, "%d,census,0,0,%d,%d,0,0,0,0,0\n", s_frame, nVeh, nPed);

    // Flushed every sample: the game is killed by `timeout`, never exits
    // cleanly, so anything still buffered is lost. Measured cost is
    // irrelevant next to a 1.5s frame.
    fflush(s_out);
}
