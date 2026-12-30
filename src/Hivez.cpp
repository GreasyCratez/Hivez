// Hivez - eight tuned combs and a pad that moves between four sounds. The sound is made in hv_engine.h; this file is the
// front panel: parameters, the morph pad and its four corners, the step sequence, programs and the clock.
//
//   in -> Grit -> 8 combs (Interval, Level, Decay each; Polarity) -> Flatten -> level match -> soft clip -> Mix -> Level
//
// The morph pad: at its centre you hear your own knobs. Towards the rim the four corner sounds A B C D take over
// (eight combs and the colour knobs), and on the rim only they are heard. The pitch is shared by all of them.
//
// MIT, (c) 2026 GreasyCratez.
#include "mpc_plugin.h"
#include "gc_preset_report.h"
#include "hv_engine.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include <utility>
#include <vector>

namespace {
constexpr int kN = hv::kCombs, kPaths = 12, kSteps = 8;
// Order and ids are permanent once released.
enum P {
    pLevel, pPitch, pDecay, pMix, pPolarity, pFlatten, pMorphX, pMorphY, pEngage, pHold,
    pGlide, pChord, pGrit, pSpray, pTime, pDrift, pRate, pRoot, pOctave, pSync, pReverse, pPath,
    pSteps, pStepRate, pStep1, pWidth = pStep1 + kSteps, pLowCut, pTails,
    pIv1, pLv1 = pIv1 + kN, pDc1 = pLv1 + kN,
    pLockIv = pDc1 + kN, pLockLv, pLockDc, pLockCol,
    pStoreA, pDiceA = pStoreA + 4,
    bSwap = pDiceA + 4, bDrag, bStuck, bCross, bJam, bStarve, bBleed, bBend, kCount
};

const char* const kRoots[] = {"Knob", "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
const char* const kChordNames[] = {"Off", "Octaves", "Fifths", "Major", "Minor", "Sus4", "Maj7", "Min9", "Harmonics", "Stacked 4ths", "Cluster", "Penta"};
constexpr int kChords = 12;
const float kChordSemis[kChords][kN] = {
    {0, 0, 0, 0, 0, 0, 0, 0},
    {-12, 0, 0, 12, 12, 24, 24, 36},
    {-12, -5, 0, 7, 12, 19, 24, 31},
    {-12, 0, 4, 7, 12, 16, 19, 24},
    {-12, 0, 3, 7, 12, 15, 19, 24},
    {-12, 0, 5, 7, 12, 17, 19, 24},
    {-12, 0, 4, 7, 11, 12, 16, 23},
    {-12, 0, 3, 7, 10, 14, 15, 22},
    {0, 12, 19.02f, 24, 27.86f, 31.02f, 33.69f, 36},
    {-10, -5, 0, 5, 10, 15, 20, 25},
    {-2, -1, 0, 1, 2, 3, 5, 6},
    {-12, 0, 2, 4, 7, 9, 12, 16},
};
struct Beat { float beats; const char* name; };
const Beat kRates[] = {{64, "16 Bars"}, {32, "8 Bars"}, {16, "4 Bars"}, {8, "2 Bars"}, {4, "1 Bar"}, {2, "1/2"}, {1, "1/4"}, {.5f, "1/8"}};
const Beat kStepBeats[] = {{.25f, "1/16"}, {.5f, "1/8"}, {1, "1/4"}, {2, "1/2"}, {4, "1 Bar"}, {8, "2 Bars"}};
const char* const kPathNames[kPaths] = {"Orbit", "Eight", "Clover", "Cell", "Waggle", "Spiral", "Pendulum", "Square", "Zigzag", "Braid", "Star", "Wander"};

inline float msOf(float v, float lo, float hi) { return lo * std::pow(hi / lo, hv::clampf(v * .01f, 0, 1)); }
inline float glideS(float v) { return v < .5f ? 0.f : msOf(v, 5, 4000) * .001f; }
inline float sprayMs(float v) { return 100.f * (v * .01f) * (v * .01f); }
inline float timeMs(float v) { return msOf(v, 10, 2000); }
inline float rateHz(float v) { return .01f * std::pow(200.f, hv::clampf(v * .01f, 0, 1)); }
inline float lowCutHz(float v) { return v < .5f ? 0.f : 20.f * std::pow(40.f, v * .01f); }
inline float decayMulOf(float v) { return std::pow(16.f, v * .01f); }

// Drift path k at phase t (0..1): a point inside -1..1. Ours.
inline void pathAt(int k, float t, float& x, float& y)
{
    const float a = 6.2831853f * t, tri = 1.f - 4.f * std::fabs(t - .5f);
    switch (k) {
    case 0: x = std::cos(a); y = std::sin(a); break;
    case 1: x = std::sin(a); y = std::sin(2 * a) * .8f; break;
    case 2: x = std::cos(a) * std::cos(2 * a); y = std::sin(a) * std::cos(2 * a); break;
    case 3: {                                                  // round one six-sided cell
        const int i = std::min(5, int(t * 6));
        const float f = t * 6 - i, a0 = 1.04719755f * i, a1 = 1.04719755f * (i + 1);
        x = hv::lerp(std::cos(a0), std::cos(a1), f); y = hv::lerp(std::sin(a0), std::sin(a1), f); break; }
    case 4: {                                                  // the bee's waggle: two loops with a shaking run between
        x = .85f * std::sin(a) + .12f * std::sin(14 * a) * std::max(0.f, std::cos(a)); y = .85f * std::sin(2 * a) * .7f + .1f * std::sin(a); break; }
    case 5: { const float r = .15f + .85f * (1.f - std::fabs(2 * t - 1)); x = r * std::cos(4 * a); y = r * std::sin(4 * a); break; }
    case 6: x = std::sin(a); y = .6f * std::cos(2 * a) - .3f; break;
    case 7: {
        const float u = t * 4; const int i = std::min(3, int(u)); const float f = u - i;
        static const float cx[5] = {-1, 1, 1, -1, -1}, cy[5] = {1, 1, -1, -1, 1};
        x = hv::lerp(cx[i], cx[i + 1], f); y = hv::lerp(cy[i], cy[i + 1], f); break; }
    case 8: { x = tri; const float u = t * 6; y = 1.f - 4.f * std::fabs((u - std::floor(u)) - .5f); y *= .8f; break; }
    case 9: x = std::sin(3 * a); y = std::sin(2 * a + .9f); break;
    case 10: x = .6f * std::cos(2 * a) + .4f * std::cos(3 * a); y = .6f * std::sin(2 * a) - .4f * std::sin(3 * a); break;
    default: x = .6f * std::sin(a) + .4f * std::sin(5 * a + 1.f); y = .6f * std::sin(2 * a + 2.f) + .4f * std::sin(3 * a); break;
    }
    x = hv::clampf(x, -1, 1); y = hv::clampf(y, -1, 1);
}

// The pad's blend: how much of the corners (amt) and of which (A top left, B top right, C bottom left, D bottom right).
inline void padWeights(float x, float y, float& amt, float w[4])
{
    x = hv::clampf(x, 0, 1); y = hv::clampf(y, 0, 1);
    amt = std::max(std::fabs(2 * x - 1), std::fabs(2 * y - 1));
    w[0] = (1 - x) * y; w[1] = x * y; w[2] = (1 - x) * (1 - y); w[3] = x * (1 - y);
}

// A sound blended: pitch steps in semitones, decay and time by ratio, the rest straight.
inline hv::Sound blend(const hv::Sound& own, const hv::Sound c[4], float x, float y)
{
    float amt, w[4];
    padWeights(x, y, amt, w);
    if (amt <= 0) return own;
    auto mix = [&](float a, float b0, float b1, float b2, float b3) { return a + amt * (w[0] * b0 + w[1] * b1 + w[2] * b2 + w[3] * b3 - a); };
#define HV_LIN(f) mix(own.f, c[0].f, c[1].f, c[2].f, c[3].f)
#define HV_LOG(f) std::exp(mix(std::log(own.f), std::log(c[0].f), std::log(c[1].f), std::log(c[2].f), std::log(c[3].f)))
    hv::Sound r;
    for (int k = 0; k < kN; k++) { r.iv[k] = HV_LIN(iv[k]); r.lv[k] = HV_LIN(lv[k]); r.dc[k] = HV_LOG(dc[k]); }
    r.polarity = HV_LIN(polarity); r.grit = HV_LIN(grit); r.spray = HV_LIN(spray); r.flatten = HV_LIN(flatten); r.time = HV_LOG(time);
#undef HV_LIN
#undef HV_LOG
    return r;
}

constexpr int kSoundFloats = 3 * kN + 5;
inline void toFloats(const hv::Sound& s, float* f)
{
    for (int k = 0; k < kN; k++) { f[k] = s.iv[k]; f[kN + k] = s.lv[k]; f[2 * kN + k] = s.dc[k]; }
    float* t = f + 3 * kN; t[0] = s.polarity; t[1] = s.grit; t[2] = s.spray; t[3] = s.flatten; t[4] = s.time;
}
inline hv::Sound fromFloats(const float* f)
{
    auto ok = [](float v, float lo, float hi, float d) { return std::isfinite(v) ? hv::clampf(v, lo, hi) : d; };
    hv::Sound s;
    for (int k = 0; k < kN; k++) { s.iv[k] = ok(f[k], -84, 84, 0); s.lv[k] = ok(f[kN + k], 0, 1, 0); s.dc[k] = ok(f[2 * kN + k], .05f, 5, 1); }
    const float* t = f + 3 * kN;
    s.polarity = ok(t[0], 0, 1, .3f); s.grit = ok(t[1], 0, 1, 0); s.spray = ok(t[2], 0, .1f, .012f); s.flatten = ok(t[3], 0, 1, .5f); s.time = ok(t[4], .01f, 2, .39f);
    return s;
}

// The factory corner sounds (our own), by name.
struct Cell { int chord; float shift, detune, decay, tilt, pol, grit, sprayMsv, flat, timeMsv; };
enum Cells { Hum, Glass, Organ, Tubes, Pluck, Drone, Hollow, Swarm, Bells, Low, Rain, Choir, Tight, Wide, Rust, High, kCells };
const Cell kCell[kCells] = {
    /*Hum*/    {2, 0, .10f, 2.5f, -.3f, .0f, 0, 12, .5f, 390},
    /*Glass*/  {6, 12, .06f, 3.2f, .2f, .0f, 0, 8, .6f, 300},
    /*Organ*/  {1, 0, .04f, 4.0f, -.1f, .0f, 0, 10, .7f, 500},
    /*Tubes*/  {2, -12, .08f, 1.8f, 0, 1.f, 0, 12, .4f, 250},
    /*Pluck*/  {3, 0, .03f, .25f, -.1f, .15f, 0, 6, .2f, 120},
    /*Drone*/  {0, -12, .35f, 5.0f, -.4f, .2f, .15f, 30, .8f, 800},
    /*Hollow*/ {4, 0, .12f, 2.0f, -.1f, .9f, 0, 15, .5f, 400},
    /*Swarm*/  {10, 0, .45f, 3.0f, 0, .1f, .5f, 25, .7f, 300},
    /*Bells*/  {8, 0, .02f, 3.5f, .1f, .0f, 0, 5, .3f, 350},
    /*Low*/    {2, -24, .15f, 2.2f, -.5f, .3f, 0, 20, .5f, 450},
    /*Rain*/   {11, 24, .2f, .6f, .1f, .0f, .7f, 45, .6f, 150},
    /*Choir*/  {7, 0, .25f, 4.5f, -.2f, .4f, .2f, 35, .9f, 600},
    /*Tight*/  {9, 0, .05f, .12f, 0, .0f, 0, 4, .0f, 90},
    /*Wide*/   {5, 0, .18f, 3.0f, .0f, .5f, .1f, 18, .6f, 390},
    /*Rust*/   {10, -7, .5f, 1.2f, 0, .7f, .8f, 70, .5f, 200},
    /*High*/   {3, 24, .1f, 1.5f, .3f, .0f, .25f, 14, .4f, 220},
};
inline hv::Sound cellSound(int i)
{
    const Cell& c = kCell[i < 0 || i >= kCells ? 0 : i];
    hv::Sound s;
    for (int k = 0; k < kN; k++) {
        const float u = float(k) / (kN - 1);
        s.iv[k] = kChordSemis[c.chord][k] + c.shift + c.detune * (float((k * 5) % 8) - 3.5f) / 3.5f;
        s.lv[k] = hv::clampf(.75f + c.tilt * (u - .5f), .2f, 1.f);
        s.dc[k] = hv::clampf(c.decay * (1.f - .25f * u), .05f, 5.f);
    }
    s.polarity = c.pol; s.grit = c.grit; s.spray = c.sprayMsv * .001f; s.flatten = c.flat; s.time = c.timeMsv * .001f;
    return s;
}
}  // namespace

class Hivez : public mpc::Plugin
{
    static mpc::PluginInfo infoForHost()
    {
        mpc::PluginInfo i;
        i.name = "Hivez"; i.vendor = "GreasyCratez";
        i.uniqueId = MPC_FOURCC('H', 'v', 'e', 'z');
        i.version = 1000; i.isInstrument = false;
        i.numInputs = i.numOutputs = 2; i.tailSamples = 44100 * 6;
        return i;
    }

public:
    hv::Engine engine;                     // public: the tests look at what it did
    hv::Sound corner[4], heard;
    float padX = .5f, padY = .5f, bpm = 120;
    int stepNow = 0;

    Hivez() : mpc::Plugin(infoForHost())
    {
        addParam(mpc::floatParam("level", "Level", -24, 12, 0, "", 1));             // harmless when the host nudges it
        addParam(mpc::logParam("pitch", "Pitch", 20, 8000, 220, "", 2));
        addParam(mpc::intParam("decay", "Decay", -100, 100, 0, ""));                 // a trim on all eight
        addParam(mpc::intParam("mix", "Mix", 0, 100, 60, ""));
        addParam(mpc::intParam("polarity", "Polarity", 0, 100, 30, ""));
        addParam(mpc::intParam("flatten", "Flatten", 0, 100, 50, ""));
        addParam(mpc::intParam("morph_x", "Morph X", 0, 100, 50, ""));
        addParam(mpc::intParam("morph_y", "Morph Y", 0, 100, 50, ""));
        addParam(mpc::boolParam("engage", "Engage", true));
        addParam(mpc::boolParam("hold", "Hold", false));
        addParam(mpc::floatParam("glide", "Glide", 0, 100, 27, "", 1));
        addParam(mpc::choiceParam("chord", "Chord", std::vector<std::string>(kChordNames, kChordNames + kChords), 0));
        addParam(mpc::intParam("grit", "Grit", 0, 100, 0, ""));
        addParam(mpc::floatParam("spray", "Spray", 0, 100, 35, "", 1));
        addParam(mpc::floatParam("time", "Time", 0, 100, 69, "", 1));
        addParam(mpc::intParam("drift", "Drift", 0, 100, 0, ""));
        addParam(mpc::floatParam("rate", "Rate", 0, 100, 45, "", 1));
        addParam(mpc::choiceParam("root", "Root", std::vector<std::string>(kRoots, kRoots + 13), 0));
        addParam(mpc::intParam("octave", "Octave", -2, 2, 0, ""));
        addParam(mpc::choiceParam("sync", "Sync", {"Free", "Sync"}, 0));
        addParam(mpc::boolParam("reverse", "Reverse", false));
        addParam(mpc::choiceParam("path", "Path", std::vector<std::string>(kPathNames, kPathNames + kPaths), 0));
        addParam(mpc::choiceParam("steps", "Steps", {"Off", "2", "3", "4", "5", "6", "7", "8"}, 0));
        addParam(mpc::choiceParam("step_rate", "Step Rate", {"1/16", "1/8", "1/4", "1/2", "1 Bar", "2 Bars"}, 2));
        for (int k = 0; k < kSteps; k++) {
            static const int def[kSteps] = {0, 0, 7, 5, 0, 3, 10, 7};
            addParam(mpc::intParam(("step" + std::to_string(k + 1)).c_str(), ("Step " + std::to_string(k + 1)).c_str(), -24, 24, def[k], ""));
        }
        addParam(mpc::intParam("width", "Width", 0, 100, 0, ""));
        addParam(mpc::intParam("low_cut", "Low Cut", 0, 100, 0, ""));
        addParam(mpc::boolParam("tails", "Tails", false));
        const hv::Sound d = initSound();
        for (int k = 0; k < kN; k++) { const std::string n = std::to_string(k + 1); addParam(mpc::floatParam(("iv" + n).c_str(), ("Interval " + n).c_str(), -48, 48, d.iv[k], "", 2)); }
        for (int k = 0; k < kN; k++) { const std::string n = std::to_string(k + 1); addParam(mpc::intParam(("lv" + n).c_str(), ("Level " + n).c_str(), 0, 100, int(d.lv[k] * 100 + .5f), "")); }
        for (int k = 0; k < kN; k++) { const std::string n = std::to_string(k + 1); addParam(mpc::logParam(("dc" + n).c_str(), ("Decay " + n).c_str(), .05f, 5, d.dc[k], "", 2)); }
        addParam(mpc::boolParam("lock_iv", "Lock Interval", false));
        addParam(mpc::boolParam("lock_lv", "Lock Level", false));
        addParam(mpc::boolParam("lock_dc", "Lock Decay", false));
        addParam(mpc::boolParam("lock_col", "Lock Colour", false));
        static const char* const L[4] = {"A", "B", "C", "D"};
        for (int k = 0; k < 4; k++) addParam(mpc::boolParam((std::string("store") + L[k]).c_str(), (std::string("Store ") + L[k]).c_str(), false));
        for (int k = 0; k < 4; k++) addParam(mpc::boolParam((std::string("dice") + L[k]).c_str(), (std::string("Dice ") + L[k]).c_str(), false));
        addParam(mpc::intParam("b_swap", "Swap", 0, 100, 0, ""));
        addParam(mpc::intParam("b_drag", "Drag", 0, 100, 0, ""));
        addParam(mpc::intParam("b_stuck", "Stuck Comb", 0, 100, 0, ""));
        addParam(mpc::intParam("b_cross", "Crossed", 0, 100, 0, ""));
        addParam(mpc::intParam("b_jam", "Grit Jam", 0, 100, 0, ""));
        addParam(mpc::intParam("b_starve", "Starve", 0, 100, 0, ""));
        addParam(mpc::intParam("b_bleed", "Bleed", 0, 100, 0, ""));
        addParam(mpc::boolParam("b_bend", "Bend", false));
        programs();
        loadCorners(0);
    }

    void prepare(double rate, int) override
    {
        fs = float(rate > 0 ? rate : 44100);
        engine.prepare(fs);
        drift = 0; stepClock = 0;
    }
    // reset() is deliberately not overridden: the framework calls it after every preset pick, and emptying the combs there
    // would click. prepare() starts from empty.

    // The corners travel with the project.
    void saveExtraState(std::vector<uint8_t>& out) override
    {
        out.clear();
        const char magic[4] = {'H', 'V', 'Z', '1'};
        out.insert(out.end(), magic, magic + 4);
        out.push_back(uint8_t(currentProgram()));
        const hv::Sound* c = pending.load(std::memory_order_acquire) ? staged : corner;
        for (int k = 0; k < 4; k++) {
            float f[kSoundFloats];
            toFloats(c[k], f);
            const uint8_t* b = reinterpret_cast<const uint8_t*>(f);
            out.insert(out.end(), b, b + sizeof f);
        }
    }
    void loadExtraState(const uint8_t* data, size_t size) override
    {
        if (!data || size < 5 + 4 * kSoundFloats * sizeof(float) || std::memcmp(data, "HVZ1", 4) != 0) return;
        pending.store(false, std::memory_order_release);
        for (int k = 0; k < 4; k++) {
            float f[kSoundFloats];
            std::memcpy(f, data + 5 + size_t(k) * sizeof f, sizeof f);
            staged[k] = fromFloats(f);
        }
        pending.store(true, std::memory_order_release);
    }

    bool formatValue(int i, float v, std::string& out) override
    {
        char s[40];
        const int n = int(std::floor(v + .5f));
        if (i == pLevel) std::snprintf(s, sizeof s, v > .04f ? "+%.1f dB" : v < -.04f ? "%.1f dB" : "0.0 dB", double(v));
        else if (i == pPitch) {
            const float hz = tuned(v, getInt(pRoot), getInt(pOctave));
            const int midi = int(std::floor(12.f * std::log2(hz / 440.f) + 69.5f));
            std::snprintf(s, sizeof s, hz < 1000 ? "%.0f Hz %s%d" : "%.0f Hz %s%d", double(hz), kRoots[1 + ((midi % 12) + 12) % 12], midi / 12 - 1);
        }
        else if (i == pDecay) { if (n == 0) std::snprintf(s, sizeof s, "As Set"); else std::snprintf(s, sizeof s, "x %.2f", double(decayMulOf(v))); }
        else if (i == pGlide) { const float t = glideS(v); if (t <= 0) std::snprintf(s, sizeof s, "Off"); else if (t < 1) std::snprintf(s, sizeof s, "%.0f ms", double(t * 1000)); else std::snprintf(s, sizeof s, "%.2f s", double(t)); }
        else if (i == pSpray) std::snprintf(s, sizeof s, "%.0f ms", double(sprayMs(v)));
        else if (i == pTime) { const float t = timeMs(v); if (t < 1000) std::snprintf(s, sizeof s, "%.0f ms", double(t)); else std::snprintf(s, sizeof s, "%.2f s", double(t / 1000)); }
        else if (i == pRate) {
            if (getInt(pSync) == 1) std::snprintf(s, sizeof s, "%s", kRates[std::min(7, int(v * .08f))].name);
            else std::snprintf(s, sizeof s, "%.2f Hz", double(rateHz(v)));
        }
        else if (i == pOctave || (i >= pStep1 && i < pStep1 + kSteps)) { if (n == 0) std::snprintf(s, sizeof s, "0"); else std::snprintf(s, sizeof s, i == pOctave ? "%+d oct" : "%+d st", n); }
        else if (i == pLowCut) { if (n == 0) std::snprintf(s, sizeof s, "Off"); else std::snprintf(s, sizeof s, "%.0f Hz", double(lowCutHz(v))); }
        else if (i >= pIv1 && i < pIv1 + kN) std::snprintf(s, sizeof s, "%+.2f st", double(v));
        else if (i >= pDc1 && i < pDc1 + kN) { if (v < 1) std::snprintf(s, sizeof s, "%.0f ms", double(v * 1000)); else std::snprintf(s, sizeof s, "%.2f s", double(v)); }
        else if (i == pEngage || i == pHold || i == pChord || i == pRoot || i == pSync || i == pReverse || i == pPath || i == pSteps || i == pStepRate
                 || i == pTails || i == bBend || (i >= pLockIv && i < bSwap)) return false;
        else std::snprintf(s, sizeof s, "%d %%", n);
        out = s;
        return true;
    }

    // Root picks the note; the Pitch knob then picks its octave. Octave shifts either way.
    static float tuned(float knobHz, int root, int octave)
    {
        float hz = knobHz;
        if (root > 0) {
            const float midi = 12.f * std::log2(knobHz / 440.f) + 69.f;
            const float note = 12.f * std::floor((midi + .5f) / 12.f) + float(root - 1);
            hz = 440.f * std::pow(2.f, (note - 69.f) / 12.f);
        }
        return hv::clampf(hz * std::pow(2.f, float(octave)), 20.f, 8000.f);
    }

    // What the knobs say, before the pad.
    hv::Sound ownSound() const
    {
        hv::Sound s;
        const int chord = std::max(0, std::min(kChords - 1, getInt(pChord)));
        for (int k = 0; k < kN; k++) { s.iv[k] = kChordSemis[chord][k] + get(pIv1 + k); s.lv[k] = get(pLv1 + k) * .01f; s.dc[k] = get(pDc1 + k); }
        s.polarity = get(pPolarity) * .01f; s.grit = get(pGrit) * .01f; s.spray = sprayMs(get(pSpray)) * .001f;
        s.flatten = get(pFlatten) * .01f; s.time = timeMs(get(pTime)) * .001f;
        return s;
    }

    hv::Settings settings(const mpc::ProcessContext& ctx)
    {
        const int n = ctx.numFrames;
        const float sr = float(ctx.sampleRate > 1000 ? ctx.sampleRate : 44100);
        const bool tempo = ctx.transport.valid && ctx.transport.tempoValid && ctx.transport.bpm >= 20 && ctx.transport.bpm <= 400;
        bpm = tempo ? float(ctx.transport.bpm) : 120.f;
        const bool song = tempo && ctx.transport.playing && ctx.transport.ppqValid && ctx.transport.ppqPos >= 0;
        const bool bent = getBool(bBend);
        hv::Settings s;

        // the pad, and its drift
        padX = get(pMorphX) * .01f; padY = get(pMorphY) * .01f;
        const float dr = get(pDrift) * .01f;
        if (getInt(pSync) == 1) {
            const float beats = kRates[std::min(7, int(get(pRate) * .08f))].beats;
            if (song) drift = std::fmod(ctx.transport.ppqPos / beats, 1.0);
            else drift += double(n) / sr * bpm / 60.0 / beats;
        }
        else drift += double(n) / sr * rateHz(get(pRate));
        drift -= std::floor(drift);
        if (dr > 0) {
            float px, py;
            const float t = getBool(pReverse) ? float(1.0 - drift) : float(drift);
            pathAt(getInt(pPath), t - std::floor(t), px, py);
            padX = hv::lerp(padX, .5f + .5f * px, dr);
            padY = hv::lerp(padY, .5f + .5f * py, dr);
        }
        float x = padX, y = padY;
        if (bent) { const float c = get(bCross) * .01f; x = hv::lerp(x, y, c); y = hv::lerp(y, 1.f - padX, c); }
        s.s = blend(ownSound(), corner, x, y);
        heard = s.s;

        // the step sequence: root notes counted from the song, or from our own clock
        const int steps = getInt(pSteps) > 0 ? getInt(pSteps) + 1 : 0;
        float semis = 0;
        if (steps) {
            const float beats = kStepBeats[std::max(0, std::min(5, getInt(pStepRate)))].beats;
            if (song) stepClock = ctx.transport.ppqPos / beats;
            const long long at = (long long)std::floor(stepClock + 1e-6);
            stepNow = int(at % steps);
            semis = get(pStep1 + stepNow);
            if (!song) stepClock += double(n) / sr * bpm / 60.0 / beats;
        }
        else { stepClock = 0; stepNow = 0; }
        s.pitch = hv::clampf(tuned(get(pPitch), getInt(pRoot), getInt(pOctave)) * std::pow(2.f, semis / 12.f), 20.f, 8000.f);

        s.glide = glideS(get(pGlide));
        s.decayMul = decayMulOf(get(pDecay));
        s.mix = get(pMix) * .01f;
        s.level = std::pow(10.f, get(pLevel) * .05f);
        s.width = get(pWidth) * .01f;
        s.lowCut = lowCutHz(get(pLowCut));
        s.engage = getBool(pEngage); s.hold = getBool(pHold); s.tails = getBool(pTails);
        if (bent) {
            s.bSwap = get(bSwap) * .01f; s.bDrag = get(bDrag) * .01f; s.bStuck = get(bStuck) * .01f;
            s.bJam = get(bJam) * .01f; s.bStarve = get(bStarve) * .01f; s.bBleed = get(bBleed) * .01f;
        }
        return s;
    }

    // A new roll of one corner; a locked row keeps what the corner had.
    void dice(int k)
    {
        hv::Sound s = corner[k];
        auto u = [this]() { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return float(rnd >> 8) * 5.9604645e-8f; };
        if (!getBool(pLockIv)) {
            const int chord = 1 + int(u() * (kChords - 1.001f));
            const float shift = 12.f * float(int(u() * 3) - 1), det = u() * .3f;
            for (int j = 0; j < kN; j++) s.iv[j] = hv::clampf(kChordSemis[chord][j] + shift + (u() - .5f) * det, -48.f, 48.f);
        }
        if (!getBool(pLockLv)) for (int j = 0; j < kN; j++) s.lv[j] = .35f + .65f * u();
        if (!getBool(pLockDc)) { const float base = .1f * std::pow(40.f, u()); for (int j = 0; j < kN; j++) s.dc[j] = hv::clampf(base * (.6f + .8f * u()), .05f, 5.f); }
        if (!getBool(pLockCol)) {
            s.polarity = u(); s.grit = u() < .5f ? 0.f : u() * .6f; s.spray = .005f + .035f * u(); s.flatten = .7f * u(); s.time = .05f * std::pow(12.f, u());
        }
        corner[k] = s;
    }

    void process(mpc::ProcessContext& ctx) override
    {
        const int n = ctx.numFrames;
        if (n <= 0 || ctx.numOutputs < 1 || !ctx.outputs) return;

        // the corners: a loaded project's, or the program's own
        if (pending.exchange(false, std::memory_order_acq_rel)) { for (int k = 0; k < 4; k++) corner[k] = staged[k]; cornersFor = currentProgram(); }
        else if (currentProgram() != cornersFor) loadCorners(currentProgram());

        // Store and Dice: act once as they are pressed, then let go of themselves
        for (int i = pStoreA; i < pStoreA + 8; i++) {
            const bool on = getBool(i);
            if (on) {
                if (i < pDiceA) corner[i - pStoreA] = heard; else dice(i - pDiceA);
                set(i, 0.f);
                release |= 1u << (i - pStoreA);
            }
        }

        hv::Settings s = settings(ctx);

        // In-place buffers are fine: every chunk is copied before anything is written.
        const float* in[2] = {nullptr, nullptr};
        for (int c = 0; c < 2; c++) if (ctx.inputs && ctx.numInputs > 0) in[c] = ctx.inputs[std::min(c, ctx.numInputs - 1)];
        float zero[hv::kChunk], spare[hv::kChunk];
        for (int at = 0; at < n;) {
            const int m = std::min(n - at, hv::kChunk);
            if (!in[0] || !in[1]) std::fill(zero, zero + m, 0.f);
            engine.process(s, in[0] ? in[0] + at : zero, in[1] ? in[1] + at : zero, ctx.outputs[0] + at,
                           ctx.numOutputs > 1 && ctx.outputs[1] ? ctx.outputs[1] + at : spare, m);
            at += m;
        }

        // tell the screen the buttons are up again
        for (int k = 0; release && k < 8; k++)
            if (release & (1u << k)) { release &= ~(1u << k); notifyHostParameterChanged(pStoreA + k); }
    }

private:
    static hv::Sound initSound()
    {
        hv::Sound s;
        static const float iv[kN] = {0, 7.02f, 12.05f, -12.04f, 19.03f, .08f, 16, 24.02f}, lv[kN] = {.8f, .65f, .6f, .6f, .45f, .65f, .4f, .35f};
        static const float dc[kN] = {2.2f, 1.8f, 1.6f, 2.4f, 1.2f, 2.0f, 1.1f, .9f};
        for (int k = 0; k < kN; k++) { s.iv[k] = iv[k]; s.lv[k] = lv[k]; s.dc[k] = dc[k]; }
        return s;
    }
    void loadCorners(int prog)
    {
        cornersFor = prog;
        const int i = prog >= 0 && prog < int(cornerSets.size()) / 4 ? prog : 0;
        if (cornerSets.size() >= 4) for (int k = 0; k < 4; k++) corner[k] = cellSound(cornerSets[size_t(i * 4 + k)]);
    }

    using Set = std::initializer_list<std::pair<int, float>>;
    // name, the four corners, the chord-and-detune of its combs, then what differs from the defaults
    void prog(const char* name, int a, int b, int c, int d, int cell, Set set)
    {
        std::vector<float> v((size_t)kCount, 0.f);
        for (int i = 0; i < kCount; i++) v[(size_t)i] = param(i).def;
        if (cell >= 0) {
            const hv::Sound s = cellSound(cell);
            for (int k = 0; k < kN; k++) { v[size_t(pIv1 + k)] = hv::clampf(s.iv[k], -48, 48); v[size_t(pLv1 + k)] = std::floor(s.lv[k] * 100 + .5f); v[size_t(pDc1 + k)] = s.dc[k]; }
            v[pPolarity] = std::floor(s.polarity * 100 + .5f); v[pGrit] = std::floor(s.grit * 100 + .5f);
            v[pSpray] = 100.f * std::sqrt(s.spray * 10.f); v[pFlatten] = std::floor(s.flatten * 100 + .5f);
            v[pTime] = 100.f * std::log(s.time / .01f) / std::log(200.f);
        }
        for (auto& p : set) v[(size_t)p.first] = p.second;
        for (int k : {a, b, c, d}) cornerSets.push_back(k);
        addProgram(name, v);
    }
    static float hz(int midi) { return 440.f * std::pow(2.f, float(midi - 69) / 12.f); }
    void programs()
    {
        prog("Init", Glass, Hollow, Pluck, Drone, -1, {});
        // struck: short rings that turn drums into pitched hits
        prog("Tuned Skins", Pluck, Tight, Tubes, Bells, Pluck, {{pPitch, hz(48)}, {pMix, 70}, {pLevel, 0}});
        prog("Hex Marimba", Tight, Pluck, Bells, Low, Pluck, {{pLevel, 0.5f}, {pPitch, hz(55)}, {pDecay, 20}, {pMix, 80}, {pPolarity, 85}});
        prog("Tight Chitin", Tight, High, Pluck, Rust, Tight, {{pLevel, 0.5f}, {pPitch, hz(60)}, {pMix, 65}, {pLevel, 1}});
        prog("Kick Cellar", Low, Tubes, Tight, Drone, Low, {{pPitch, hz(57)}, {pDecay, -30}, {pMix, 55}});
        prog("Snare Comet", Rain, High, Pluck, Glass, High, {{pPitch, hz(55)}, {pDecay, -40}, {pMix, 50}, {pWidth, 70}});
        // chords
        prog("Open Fifths", Hum, Organ, Tubes, Wide, Hum, {{pPitch, hz(45)}});
        prog("Major Comb", Glass, Organ, Pluck, Choir, Glass, {{pPitch, hz(48)}, {pIv1, -12}, {pMix, 55}});
        prog("Minor Haze", Hollow, Choir, Drone, Glass, Hollow, {{pLevel, 1.0f}, {pPitch, hz(50)}, {pTails, 1}});
        prog("Suspended Cell", Wide, Organ, Hum, Bells, Wide, {{pPitch, hz(52)}, {pWidth, 60}});
        // bells and metal
        prog("Brass Frame", Bells, Glass, Rust, Organ, Bells, {{pPitch, hz(57)}, {pMix, 55}, {pWidth, 40}});
        prog("Cold Girder", Rust, Bells, Swarm, Low, Rust, {{pPitch, hz(43)}, {pMix, 65}});
        prog("Cathedral Wax", Choir, Organ, Glass, Drone, Choir, {{pPitch, hz(45)}, {pMix, 50}, {pWidth, 80}, {pTails, 1}});
        prog("Endless Comb", Drone, Organ, Choir, Hum, Drone, {{pPitch, hz(45)}, {pDecay, 30}, {pMix, 60}});
        // hollow
        prog("Reed Pipe", Tubes, Hollow, Pluck, Low, Tubes, {{pPitch, hz(58)}, {pPolarity, 100}, {pMix, 70}});
        prog("Bottle Bank", Hollow, Tubes, Tight, Wide, Hollow, {{pLevel, 1.0f}, {pPitch, hz(62)}, {pDecay, -35}, {pPolarity, 100}});
        // grit
        prog("Iron Rain", Rain, Rust, Swarm, High, Rain, {{pPitch, hz(52)}, {pMix, 65}, {pWidth, 90}});
        prog("Swarm Cloud", Swarm, Choir, Rain, Drone, Swarm, {{pPitch, hz(46)}, {pMix, 60}, {pWidth, 100}});
        // moving: drift and the pad
        prog("Slow Orbit", Glass, Low, Hollow, Organ, Hum, {{pDrift, 100}, {pRate, 30}, {pPath, 0}, {pPitch, hz(48)}});
        prog("Figure Of Eight", Bells, Drone, Pluck, Tubes, Wide, {{pDrift, 85}, {pSync, 1}, {pRate, 45}, {pPath, 1}, {pPitch, hz(50)}});
        prog("Waggle Dance", Pluck, High, Low, Rust, Pluck, {{pDrift, 100}, {pSync, 1}, {pRate, 70}, {pPath, 4}, {pPitch, hz(55)}, {pDecay, 25}});
        // sequenced root notes
        prog("Four Step Walk", Hum, Glass, Tubes, Low, Hum, {{pSteps, 3}, {pStepRate, 4}, {pPitch, hz(45)}, {pStep1 + 1, -4}, {pStep1 + 2, 3}, {pStep1 + 3, -2}, {pGlide, 40}});
        prog("Eighth Bassline", Low, Pluck, Tubes, Tight, Low, {{pSteps, 7}, {pStepRate, 1}, {pPitch, hz(57)}, {pDecay, -30}, {pGlide, 10}, {pMix, 70}});
        prog("Glide Choir", Choir, Wide, Organ, Glass, Choir, {{pSteps, 1}, {pStepRate, 5}, {pStep1 + 1, 5}, {pGlide, 80}, {pPitch, hz(48)}, {pMix, 55}});
        // out of the way
        prog("Behind The Kit", Hum, Glass, Pluck, Bells, Glass, {{pMix, 25}, {pLowCut, 40}, {pPitch, hz(60)}, {pTails, 1}});
        prog("Corner Tour", Tubes, Rain, Organ, Rust, Hum, {{pMorphX, 8}, {pMorphY, 92}, {pPitch, hz(48)}, {pMix, 60}});
        prog("Far Corner", Drone, Choir, Swarm, Glass, Hum, {{pMorphX, 100}, {pMorphY, 0}, {pPitch, hz(50)}, {pMix, 55}});
        // bent
        prog("Bent: Swapped Frames", Glass, Rust, Bells, Low, Hum, {{pLevel, -1.0f}, {bBend, 1}, {bSwap, 100}, {bDrag, 35}, {pPitch, hz(48)}});
        prog("Bent: Stuck Comb", Hollow, Bells, Tight, Drone, Pluck, {{pLevel, -0.5f}, {bBend, 1}, {bStuck, 100}, {bBleed, 40}, {pPitch, hz(45)}, {pMix, 50}});
        prog("Bent: Jammed Grit", Rain, Swarm, Rust, High, Rain, {{pLevel, 0.5f}, {bBend, 1}, {bJam, 90}, {bStarve, 25}, {pPitch, hz(50)}});
        prog("Bent: Low Battery", Drone, Rust, Low, Swarm, Hum, {{bBend, 1}, {bStarve, 60}, {bDrag, 80}, {bCross, 100}, {pDrift, 60}, {pPitch, hz(45)}, {pMix, 60}});
    }

    std::vector<int> cornerSets;
    hv::Sound staged[4];
    std::atomic<bool> pending{false};
    int cornersFor = -1;
    unsigned release = 0;
    double drift = 0, stepClock = 0;
    float fs = 44100;
    uint32_t rnd = 0x9e3779b9u;
};
#ifndef HIVEZ_NO_ENTRY
GC_PLUGIN_ENTRY(Hivez)
#endif
