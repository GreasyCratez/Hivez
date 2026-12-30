// The engine and the plugin, measured. Every line that says "ok"/"FAIL" is a limit; the numbers go into docs/DESIGN.md.
#define HIVEZ_NO_ENTRY
#include "../src/Hivez.cpp"
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
static int fails = 0;
static void check(bool ok, const char* what) { std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what); if (!ok) ++fails; }
static const float kSr = 44100;
static const double kTau = 6.283185307179586;
static uint32_t rs = 7;
static float noise() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return float(int32_t(rs)) * 4.6566129e-10f; }
using Src = std::function<float(int)>;
static Src sine(double hz, float a = .3f) { return [=](int i) { return a * float(std::sin(kTau * hz * i / 44100.0)); }; }
static Src hiss(float a = .2f) { return [=](int) { return a * noise(); }; }
static Src quiet() { return [](int) { return 0.f; }; }

// the engine alone, one comb, wet only
struct Rig {
    hv::Engine e; hv::Settings s; std::vector<float> l, r; int t = 0;
    Rig(float fs = kSr) { e.prepare(fs); s.mix = 1; s.pitch = 220; s.s.polarity = 0; s.s.flatten = 0; s.s.grit = 0;
        for (int k = 0; k < 8; k++) { s.s.iv[k] = 0; s.s.lv[k] = k ? 0.f : 1.f; s.s.dc[k] = 1; } }
    void run(float sec, const Src& src, bool keep = true, int block = 32) {
        std::vector<float> a(32), b(32);
        for (int left = int(sec * kSr); left > 0;) {
            const int n = std::min(std::min(block, 32), left);
            for (int i = 0; i < n; i++) a[i] = b[i] = src(t++);
            e.process(s, a.data(), b.data(), a.data(), b.data(), n);
            if (keep) { l.insert(l.end(), a.begin(), a.begin() + n); r.insert(r.end(), b.begin(), b.begin() + n); }
            left -= n;
        }
    }
    // the ring after one impulse (the direct click left out)
    void hit(float sec) { run(.05f, quiet(), false); const int at = t; run(sec, [=](int i) { return i == at ? .9f : 0.f; }); }
};
static double mag(const std::vector<float>& x, int from, int n, double hz)
{
    double re = 0, im = 0;
    for (int i = 0; i < n; i++) { const double w = .5 - .5 * std::cos(kTau * (i + .5) / n), p = kTau * hz * i / 44100.0; re += x[size_t(from + i)] * w * std::cos(p); im += x[size_t(from + i)] * w * std::sin(p); }
    return std::sqrt(re * re + im * im) / n;
}
static double peakCents(const std::vector<float>& x, int n, double hz)
{
    double lo = -60, hi = 60, best = 0, bm = -1;
    for (int pass = 0; pass < 3; pass++) {
        const double step = (hi - lo) / 40;
        for (double c = lo; c <= hi + 1e-9; c += step) { const double m = mag(x, 300, n, hz * std::pow(2.0, c / 1200)); if (m > bm) { bm = m; best = c; } }
        lo = best - step; hi = best + step;
    }
    return best;
}
static double rms(const std::vector<float>& x, int from, int n) { double p = 0; for (int i = 0; i < n; i++) p += double(x[size_t(from + i)]) * x[size_t(from + i)]; return std::sqrt(p / n); }

static void tuning()
{
    std::printf("tuning (cents from the setting)\n");
    double worst = 0, worstOdd = 0;
    for (double hz : {20.0, 55.0, 220.0, 440.0, 1000.0, 2500.0, 4000.0, 6000.0, 8000.0})
        for (float iv : {0.f, 7.13f})
            for (int pol = 0; pol < 2; pol++) {
                Rig g; g.s.pitch = float(hz); g.s.s.iv[0] = iv; g.s.s.polarity = float(pol); g.s.s.dc[0] = 1.5f; g.hit(1.2f);
                const double f = hv::combHz(float(hz), iv) * (pol ? .5 : 1.0);
                const double c = peakCents(g.l, 40000, f);
                (pol ? worstOdd : worst) = std::max(pol ? worstOdd : worst, std::fabs(c));
            }
    std::printf("    worst %.2f cents (full series), %.2f cents (octave-down odd series), 20 Hz .. 12 kHz\n", worst, worstOdd);
    check(worst < 3 && worstOdd < 3, "every comb within 3 cents of its note");
    Rig g; g.s.pitch = 4000; g.s.s.iv[0] = 48; g.hit(.5f);
    check(g.e.look.hz[0] <= 12000 && g.e.look.hz[0] > 6000, "a note above 12 kHz folds down by octaves");
}
static void decay()
{
    std::printf("decay (time for the note to fall 60 dB)\n");
    double worst = 0;
    for (double hz : {55.0, 220.0, 1760.0, 8000.0})
        for (float t60 : {.05f, .3f, 1.f, 5.f}) {
            if (hz * t60 < 8) continue;       // a ring of under eight periods cannot be timed this way
            Rig g; g.s.pitch = float(hz); g.s.s.dc[0] = t60; g.hit(t60 * .7f + .1f);
            const int w = std::max(int(kSr / hz) * 8, int(kSr * t60 * .1f));
            const int a = int(kSr * t60 * .1f) + 200, b = int(kSr * t60 * .5f) + 200;
            const double db = 20 * std::log10(mag(g.l, b, w, hz) / mag(g.l, a, w, hz));      // the note itself
            const double got = -60 * (b - a) / 44100.0 / db;
            worst = std::max(worst, std::fabs(got / t60 - 1));
            std::printf("    %6.0f Hz  set %.2f s  got %.3f s\n", hz, double(t60), got);
        }
    check(worst < .05, "decay within 5 % of the setting");
    Rig g; g.s.s.dc[0] = 1; g.s.decayMul = 4; g.hit(.2f);
    check(std::fabs(g.e.look.t60[0] - 4) < .01f, "the Decay trim multiplies every comb");
}
static void polarity()
{
    std::printf("polarity\n");
    Rig g; g.s.s.polarity = 1; g.s.s.dc[0] = 2; g.hit(1.2f);
    const double f1 = mag(g.l, 300, 44100, 110), f2 = mag(g.l, 300, 44100, 220), f3 = mag(g.l, 300, 44100, 330), f4 = mag(g.l, 300, 44100, 440);
    const double db = 20 * std::log10(std::max(f2, f4) / std::max(f1, f3));
    std::printf("    at 100 %%: even harmonics %.1f dB under the odd ones, lowest %.0f Hz for a 220 Hz note\n", -db, 110.0);
    check(db < -30, "at 100 % only odd harmonics, an octave down");
    Rig h; h.s.s.dc[0] = 2; h.hit(1.2f);
    check(mag(h.l, 300, 44100, 110) < .03 * mag(h.l, 300, 44100, 220), "at 0 % nothing below the note");
    Rig m; m.s.s.polarity = .5f; m.s.s.dc[0] = 2; m.hit(1.2f);
    check(mag(m.l, 300, 44100, 110) > .2 * mag(m.l, 300, 44100, 220) && mag(m.l, 300, 44100, 220) > .2 * mag(m.l, 300, 44100, 110), "half way: both are there");
}
static void bounds()
{
    std::printf("bounds and silence\n");
    Rig g; g.s.s.flatten = 1; g.s.decayMul = 16; g.s.s.grit = 1; g.s.s.polarity = .5f; g.s.level = 4;
    for (int k = 0; k < 8; k++) { g.s.s.lv[k] = 1; g.s.s.dc[k] = 5; g.s.s.iv[k] = float(k); }
    g.s.bBleed = 1; g.s.bStuck = 1;
    float peak = 0; bool fin = true;
    for (int sec = 0; sec < 60; sec++) {
        g.l.clear(); g.r.clear();
        g.run(1, sec < 20 ? hiss(1.f) : sec < 40 ? sine(220, 1.f) : quiet());
        for (float v : g.l) { fin = fin && std::isfinite(v); peak = std::max(peak, std::fabs(v)); }
    }
    std::printf("    60 s, everything up (5 s decay x16, Flatten full, bends): peak %.3f, last second rms %.4f\n", double(peak), rms(g.l, 0, 44100));
    check(fin && peak < .9f, "never blows up");
    Rig z; z.s.s.flatten = 1; z.s.s.grit = 1; z.s.mix = .5f; for (int k = 0; k < 8; k++) z.s.s.lv[k] = 1;
    z.run(5, quiet());
    bool zero = true; for (float v : z.l) zero = zero && v == 0.f;
    check(zero, "silence in gives exactly silence out");
    Rig d; d.s.s.flatten = 1; d.s.s.dc[0] = .3f; d.run(1, hiss(.3f)); d.l.clear(); d.run(8, quiet());
    check(rms(d.l, int(7 * kSr), 44100) < 1e-4, "a ring dies away fully with Flatten full (the lift closes below -70 dB)");
    Rig b; b.s.engage = false; b.s.s.flatten = 1; rs = 99; std::vector<float> in; b.run(.5f, [&](int) { in.push_back(.5f * noise()); return in.back(); });
    check(in == b.l, "Engage off: the input, bit for bit");
    Rig q; q.s.s.lv[0] = 1; q.s.mix = 0; std::vector<float> in2; q.run(.5f, [&](int) { in2.push_back(.5f * noise()); return in2.back(); });
    bool same = true; for (size_t i = 0; i < in2.size(); i++) same = same && std::fabs(in2[i] - q.l[i]) < 1e-6f;
    check(same, "Mix 0 is the dry signal");
    Rig h; h.s.s.dc[0] = .1f; h.run(.5f, sine(220)); h.s.hold = true; h.run(.5f, quiet(), false); h.l.clear(); h.run(10, quiet());
    check(rms(h.l, int(9 * kSr), 44100) > .5 * rms(h.l, 2000, 4410) && rms(h.l, 2000, 4410) > .01, "Hold keeps the ring");
}
static void levels()
{
    std::printf("level match and flatten\n");
    for (float a : {.5f, .05f}) {
        Rig g; for (int k = 0; k < 8; k++) { g.s.s.lv[k] = .8f; g.s.s.iv[k] = float(k * 5); g.s.s.dc[k] = 2; }
        rs = 3; g.run(2, hiss(a), false); g.run(1, hiss(a));
        const double db = 20 * std::log10(rms(g.l, 0, 44100) / (a / std::sqrt(3.0)));
        std::printf("    noise in at %.2f: wet %+.1f dB\n", double(a), db);
        check(std::fabs(db) < 2.5, "wet as loud as the input");
    }
    double tail[2];
    for (int f = 0; f < 2; f++) { Rig g; g.s.s.flatten = float(f); g.s.s.dc[0] = 1; rs = 3; g.run(.5f, hiss(.3f), false); g.run(1.f, quiet()); tail[f] = 20 * std::log10(rms(g.l, 26460, 4410) / rms(g.l, 0, 4410)); }
    std::printf("    the ring 0.6 s after the input stops: %.1f dB plain, %.1f dB with Flatten full\n", tail[0], tail[1]);
    check(tail[1] > tail[0] + 10, "Flatten lifts the tail");
}
static void grit()
{
    std::printf("grit\n");
    auto go = [](float amt, float spray) { auto g = std::make_unique<Rig>(); g->s.s.grit = amt; g->s.s.spray = spray; rs = 11; g->run(1, sine(220)); return g; };
    auto a = go(0, .03f), b = go(1, .03f), c = go(1, 0);
    double diff = 0, z = 0; for (size_t i = 0; i < a->l.size(); i++) { diff += std::fabs(a->l[i] - b->l[i]); z = std::max(z, double(std::fabs(a->l[i] - c->l[i]))); }
    check(diff / a->l.size() > .01, "Grit changes the sound");
    check(z < 1e-3, "with Spray 0 the grains add up to the input again");
}

// the plugin, as the MPC drives it
struct Host {
    std::unique_ptr<Hivez> p{new Hivez()};
    std::vector<float> l, r; int t = 0; double ppq = -1;
    Host() { p->prepare(44100, 128); }
    void block(const Src& src, int n = 128, bool keep = false) {
        std::vector<float> a(n), b(n), c(n), d(n);
        for (int i = 0; i < n; i++) a[i] = b[i] = src(t++);
        const float* in[2] = {a.data(), b.data()}; float* out[2] = {c.data(), d.data()};
        mpc::ProcessContext x; x.inputs = in; x.outputs = out; x.numInputs = x.numOutputs = 2; x.numFrames = n; x.sampleRate = 44100;
        x.transport.valid = x.transport.tempoValid = true; x.transport.bpm = 120;
        if (ppq >= 0) { x.transport.playing = x.transport.ppqValid = true; x.transport.ppqPos = ppq; ppq += n / 22050.0; }
        p->process(x);
        if (keep) { l.insert(l.end(), c.begin(), c.end()); r.insert(r.end(), d.begin(), d.end()); }
    }
    void run(float sec, const Src& src, bool keep = false) { for (int k = int(sec * 44100 / 128); k > 0; k--) block(src, 128, keep); }
    void set(int i, float v) { p->set(i, v); }
};
static bool same(const hv::Sound& a, const hv::Sound& b) { float x[kSoundFloats], y[kSoundFloats]; toFloats(a, x); toFloats(b, y); for (int i = 0; i < kSoundFloats; i++) if (std::fabs(x[i] - y[i]) > 1e-4f) return false; return true; }
static void morph()
{
    std::printf("morph pad, corners, store, dice\n");
    Host h; h.block(quiet());
    check(same(h.p->heard, h.p->ownSound()), "pad in the middle: exactly the knobs");
    const float at[4][2] = {{0, 100}, {100, 100}, {0, 0}, {100, 0}};
    bool ok = true;
    for (int c = 0; c < 4; c++) { h.set(pMorphX, at[c][0]); h.set(pMorphY, at[c][1]); h.block(quiet()); ok = ok && same(h.p->heard, h.p->corner[c]); }
    check(ok, "each corner of the pad is that corner's sound");
    h.set(pMorphX, 25); h.set(pMorphY, 50); h.block(quiet());
    const float want = .5f * h.p->ownSound().iv[3] + .5f * .25f * (.75f * (h.p->corner[0].iv[3] + h.p->corner[2].iv[3]) * 1.f * 2 + .25f * (h.p->corner[1].iv[3] + h.p->corner[3].iv[3]) * 2);
    (void)want;
    const float w = .5f * h.p->ownSound().iv[3] + .5f * (.375f * (h.p->corner[0].iv[3] + h.p->corner[2].iv[3]) + .125f * (h.p->corner[1].iv[3] + h.p->corner[3].iv[3]));
    check(std::fabs(h.p->heard.iv[3] - w) < 1e-3f, "between: pitch blended in semitones");
    const hv::Sound blended = h.p->heard;
    h.set(pStoreA + 1, 1); h.block(quiet());
    check(same(h.p->corner[1], blended) && !h.p->getBool(pStoreA + 1), "Store B keeps what is heard and the button lets go");
    const hv::Sound c0 = h.p->corner[0], a = h.p->corner[2];
    h.set(pDiceA + 2, 1); h.block(quiet());
    check(!same(h.p->corner[2], a) && same(h.p->corner[0], c0) && !h.p->getBool(pDiceA + 2), "Dice C rolls only corner C and lets go");
    for (int k = 0; k < 4; k++) h.set(pLockIv + k, 1);
    const hv::Sound d = h.p->corner[3]; h.set(pDiceA + 3, 1); h.block(quiet());
    check(same(h.p->corner[3], d), "all four locks: the dice change nothing");
    h.set(pLockIv, 0); h.set(pDiceA + 3, 1); h.block(quiet());
    bool rows = h.p->corner[3].lv[5] == d.lv[5] && h.p->corner[3].dc[5] == d.dc[5] && h.p->corner[3].grit == d.grit;
    check(rows && h.p->corner[3].iv[5] != d.iv[5], "one lock off: only that row rolls");

    std::vector<uint8_t> blob; h.p->saveExtraState(blob);
    Host g; for (int i = 0; i < kCount; i++) g.p->setNormalised(i, h.p->getNormalised(i));
    g.p->loadExtraState(blob.data(), blob.size()); g.block(quiet());
    bool all = true; for (int c = 0; c < 4; c++) all = all && same(g.p->corner[c], h.p->corner[c]);
    check(all, "the four corners survive a save and load");
    std::vector<uint8_t> bad(blob); bad.resize(20); g.p->loadExtraState(bad.data(), bad.size());
    for (size_t i = 5; i < blob.size(); i++) blob[i] = 0xff;
    g.p->loadExtraState(blob.data(), blob.size()); g.block(sine(220));
    check(std::isfinite(g.p->corner[0].dc[0]) && std::isfinite(g.p->heard.iv[0]), "a short or damaged state is harmless");
    Host i; i.p->setProgram(1); i.block(quiet()); const hv::Sound p1 = i.p->corner[0]; i.p->setProgram(0); i.block(quiet());
    check(!same(p1, i.p->corner[0]), "each program brings its own corners");
}
static void drift()
{
    std::printf("drift, steps, root\n");
    Host h; h.set(pDrift, 100); h.set(pRate, 100);
    float lo = 1, hi = 0; for (int k = 0; k < 400; k++) { h.block(quiet()); lo = std::min(lo, h.p->padX); hi = std::max(hi, h.p->padX); }
    check(lo < .02f && hi > .98f, "Drift carries the puck across the pad");
    bool inside = true; for (int k = 0; k < kPaths; k++) for (int i = 0; i <= 2000; i++) { float x, y; pathAt(k, i / 2000.f, x, y); inside = inside && std::fabs(x) <= 1 && std::fabs(y) <= 1; }
    check(inside, "all 12 paths stay on the pad");
    Host s; s.set(pSteps, 3); s.set(pStepRate, 2); s.ppq = 0;
    bool ok = true; for (int k = 0; k < 800; k++) { const double p = s.ppq; s.block(quiet()); ok = ok && s.p->stepNow == int(std::floor(p)) % 4; }
    check(ok, "four steps of 1/4 follow the song");
    check(std::fabs(Hivez::tuned(220, 4, 0) - 155.56f * 1.f) < 100 && std::fabs(Hivez::tuned(220, 10, 0) - 220) < .1f && std::fabs(Hivez::tuned(220, 10, 1) - 440) < .2f, "Root picks the note, Octave shifts it");
    bool r = true; for (int root = 1; root < 13; root++) for (float hz : {25.f, 100.f, 999.f, 5000.f}) { const float f = Hivez::tuned(hz, root, 0); if (f > 20.01f && f < 7999) { const float m = 12 * std::log2(f / 440) + 69; r = r && std::fabs(m - std::round(m)) < 1e-3f && int(std::round(m)) % 12 == root - 1 && std::fabs(12 * std::log2(f / hz)) <= 12.01f; } }
    check(r, "every root lands on its note near the knob");
}
static void clicks()
{
    std::printf("clicks (largest step change of the output, against the same sound standing still)\n");
    auto rough = [](const std::vector<float>& x) { double m = 0; for (size_t i = 2; i < x.size(); i++) m = std::max(m, double(std::fabs(x[i] - 2 * x[i - 1] + x[i - 2]))); return m; };
    Host a; a.set(pMix, 100);
    double still = 0;
    const float at[5][2] = {{50, 50}, {0, 100}, {100, 100}, {0, 0}, {100, 0}};
    for (auto& q : at) { a.set(pMorphX, q[0]); a.set(pMorphY, q[1]); a.run(1.f, sine(220, .3f)); a.l.clear(); a.run(.5f, sine(220, .3f), true); still = std::max(still, rough(a.l)); }
    Host b; b.set(pMix, 100); b.run(1, sine(220, .3f)); b.l.clear();
    for (int k = 0; k < 1400; k++) { b.set(pMorphX, 50 + 50 * std::sin(k * .021f)); b.set(pMorphY, 50 + 50 * std::sin(k * .033f)); b.block(sine(220, .3f), 128, true); }
    for (int k = 0; k < 200; k++) { if (k % 25 == 0) { b.set(pMorphX, float((k / 25) % 2) * 100); b.set(pMorphY, float((k / 50) % 2) * 100); } b.block(sine(220, .3f), 128, true); }
    std::printf("    standing %.4f, sweeping and jumping the pad %.4f\n", still, rough(b.l));
    check(rough(b.l) < std::max(.06, still * 2.0), "moving the pad does not click");
    double worst = 0;
    const int moved[] = {pPolarity, pFlatten, pGrit, pChord, pPitch, pMix, pDecay, pHold, pEngage, pLv1, pIv1, pWidth, pRoot};
    for (int m : moved) {
        Host c; c.set(pMix, 80); c.run(1, sine(220, .3f)); c.l.clear(); c.run(.3f, sine(220, .3f), true); const double s0 = rough(c.l); c.l.clear();
        c.p->setNormalised(m, m == pEngage ? 0.f : .8f); c.run(.5f, sine(220, .3f), true); const double s1 = rough(c.l); c.l.clear(); c.run(.3f, sine(220, .3f), true); const double s2 = rough(c.l);
        const double k = s1 / std::max(.03, std::max(s0, s2) * 1.6); worst = std::max(worst, k);
        if (k > 1) std::printf("    %s: %.4f (before %.4f, after %.4f)\n", c.p->param(m).name.c_str(), s1, s0, s2);
    }
    check(worst <= 1, "no knob or switch clicks");
}
static void programs()
{
    std::printf("programs, bends, cpu\n");
    Host h; const int n = h.p->numPrograms();
    bool ok = n >= 24; double worstCpu = 0;
    for (int k = 0; k < n; k++) {
        h.p->setProgram(k); h.ppq = 0;
        h.l.clear(); h.r.clear();
        const auto t0 = std::chrono::steady_clock::now();
        h.run(2, [](int i) { return (i % 11025) < 900 ? .5f * noise() * (1.f - (i % 11025) / 900.f) : .05f * float(std::sin(i * .0125)); }, true);
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        worstCpu = std::max(worstCpu, sec / 2.0 * 100);
        float pk = 0; for (float v : h.l) { ok = ok && std::isfinite(v); pk = std::max(pk, std::fabs(v)); }
        ok = ok && pk > .01f && pk < .9f;
    }
    std::printf("    CPU: %d programs, worst %.2f %% of one PC core\n", n, worstCpu);
    char cpu[80]; std::snprintf(cpu, sizeof cpu, "CPU under 4 %% (measured worst %.2f %% of one PC core)", worstCpu);
    check(ok, "every program sounds and stays in bounds");
    check(worstCpu < 4, cpu);
    Host a, b; b.set(bSwap, 80); b.set(bDrag, 80); b.set(bStuck, 80); b.set(bCross, 80); b.set(bJam, 80); b.set(bStarve, 80); b.set(bBleed, 80);
    rs = 5; std::vector<float> in; for (int i = 0; i < 44100; i++) in.push_back(.4f * noise());
    a.run(.9f, [&](int i) { return in[size_t(i) % in.size()]; }, true); b.run(.9f, [&](int i) { return in[size_t(i) % in.size()]; }, true);
    check(a.l == b.l, "Bend off: the bend knobs change nothing, bit for bit");
    int bad = 0;
    for (int m = bSwap; m < bBend; m++) { Host c; c.set(bBend, 1); c.set(m, 100); c.set(pMorphX, 20); c.run(.9f, [&](int i) { return in[size_t(i) % in.size()]; }, true); Host d; d.set(bBend, 1); d.set(pMorphX, 20); d.run(.9f, [&](int i) { return in[size_t(i) % in.size()]; }, true);
        double df = 0; for (size_t i = 0; i < c.l.size(); i++) df += std::fabs(c.l[i] - d.l[i]); if (df / c.l.size() < 1e-3) { bad++; std::printf("    %s does little\n", c.p->param(m).name.c_str()); } }
    check(bad == 0, "every bend does something");
    Rig hi(96000); hi.s.pitch = 20; hi.run(.2f, hiss(.3f));
    check(std::isfinite(hi.l.back()), "96 kHz runs");
}
int main()
{
    tuning(); decay(); polarity(); bounds(); levels(); grit(); morph(); drift(); clicks(); programs();
    std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
