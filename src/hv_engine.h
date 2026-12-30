// hv_engine.h - Hivez: the sound. Eight tuned combs in parallel, grain stage before, two-way levelling after.
//
//   in --> Low Cut --> Grit (grains from a short delay) --> 8 combs --> Flatten --> level match --> soft clip --> Mix
//
// Each comb is two feedback delay lines: one with plus feedback (rings at the note, all harmonics) and one with minus
// feedback (rings an octave lower, odd harmonics only). Polarity cross-fades between them. The fraction of a sample is
// a first-order allpass that is made exact at the note itself, so the tuning holds up to the top of the range and the
// ring loses no highs to interpolation.
//
// Every number here that the maker does not publish is our reading (docs/DESIGN.md).
// MIT, (c) 2026 GreasyCratez.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace hv {

constexpr int kCombs = 8, kChunk = 32;
constexpr float kMaxComb = 12000.f, kMinComb = 10.f, kPi = 3.14159265358979f;

inline float clampf(float x, float a, float b) { return x < a ? a : x > b ? b : x; }
inline float lerp(float a, float b, float t) { return a + (b - a) * t; }
// straight up to 0.75, never past 0.89
inline float outCeiling(float x)
{
    const float a = std::fabs(x);
    if (a <= .75f) return x;
    const float e = (a - .75f) / .14f;
    return std::copysign(.75f + .14f * e / (1.f + e), x);
}
// the comb's note in Hz: folded by octaves into the range a delay line can ring at
inline float combHz(float pitch, float semis)
{
    float f = pitch * std::pow(2.f, semis / 12.f);
    while (f > kMaxComb) f *= .5f;
    while (f < kMinComb) f *= 2.f;
    return f;
}

// One whole sound: what a morph corner holds (and the pitch, which all corners share).
struct Sound {
    float iv[kCombs] = {};                 // semitones
    float lv[kCombs] = {};                 // 0..1
    float dc[kCombs] = {};                 // seconds to fall 60 dB
    float polarity = .3f;                  // 0 full series .. 1 odd harmonics, octave lower
    float grit = 0;                        // 0..1
    float spray = .012f;                   // seconds
    float flatten = .5f;                   // 0..1
    float time = .39f;                     // seconds
};

struct Settings {
    Sound s;
    float pitch = 220;                     // Hz
    float glide = .03f;                    // seconds
    float decayMul = 1;
    float mix = .6f, level = 1, width = 0, lowCut = 0;
    bool engage = true, hold = false, tails = false;
    // bends, 0 = stock
    float bSwap = 0, bDrag = 0, bStuck = 0, bJam = 0, bStarve = 0, bBleed = 0;
};

class Engine {
public:
    struct Look { float hz[kCombs] = {}, t60[kCombs] = {}; float flatGain = 1, match = 1, pitch = 220; } look;   // for the tests

    void prepare(float sampleRate)
    {
        fs = sampleRate > 1000 ? sampleRate : 44100.f;
        int n = 1;
        while (n < int(fs / kMinComb) + 8) n <<= 1;
        mask = n - 1;
        for (auto& c : line) for (auto& p : c) for (auto& l : p) l.assign(size_t(n), 0.f);
        int g = 1;
        while (g < int(.2f * fs)) g <<= 1;
        gmask = g - 1;
        for (auto& r : ring) r.assign(size_t(g), 0.f);
        std::memset(ap, 0, sizeof(ap));
        w = gw = 0;
        first = true;
        engG = -1;
        inPow = wetPow = seen = 0; quietFor = 1; matchG = 1; env = 0; flatG = 1; dragPh = 0; grainAt[0] = 0; grainAt[1] = -1; rnd = 0x2545f491u;
        for (int c = 0; c < 2; c++) dcx[c] = dcy[c] = lc[c] = 0;
    }

    // n <= kChunk; in and out may be the same buffers.
    void process(const Settings& s, const float* inL, const float* inR, float* outL, float* outR, int n)
    {
        const float* in[2] = {inL, inR};
        float dry[2][kChunk], x[2][kChunk];
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < n; i++) {
                const float v = in[c][i];
                dry[c][i] = v;
                x[c][i] = std::isfinite(v) ? clampf(v, -4.f, 4.f) : 0.f;
            }
        const float blk = n / fs;
        const float engT = s.engage ? 1.f : 0.f;
        if (engG < 0) engG = engT;

        // DC out, Low Cut
        const float dcR = 1.f - 62.8f / fs;
        const float lcK = s.lowCut > 0 ? 1.f - std::exp(-6.2831853f * s.lowCut / fs) : 0.f;
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < n; i++) {
                const float v = x[c][i];
                float y = v - dcx[c] + dcR * dcy[c];
                dcx[c] = v; dcy[c] = std::fabs(y) < 1e-15f ? 0.f : y;
                if (lcK > 0) { lc[c] += lcK * (y - lc[c]); if (std::fabs(lc[c]) < 1e-15f) lc[c] = 0; y -= lc[c]; }
                x[c][i] = y;
            }
        float eng[kChunk];
        {
            const float step = 1.f / (.008f * fs);
            for (int i = 0; i < n; i++) { engG += clampf(engT - engG, -step, step); eng[i] = engG; }
        }
        // input power for the level match, before anything is done to it
        float pw = 0;
        for (int i = 0; i < n; i++) if (std::isfinite(dry[0][i] + dry[1][i])) pw += clampf(dry[0][i], -4.f, 4.f) * clampf(dry[0][i], -4.f, 4.f) + clampf(dry[1][i], -4.f, 4.f) * clampf(dry[1][i], -4.f, 4.f);
        pw /= 2.f * n;

        grit(s, x, n);

        // ---- pitch: glides evenly in pitch ----------------------------------------------------------------------------
        const float wantP = std::log2(clampf(s.pitch, 20.f, 8000.f));
        if (first) { logP = wantP; goalP = wantP; rateP = 0; }
        else if (wantP != goalP) { goalP = wantP; rateP = std::fabs(goalP - logP) / std::max(.012f, s.glide); }
        logP += clampf(goalP - logP, -rateP * blk, rateP * blk);
        float drag = 0;
        if (s.bDrag > 0) {                                     // the clock drags in steps
            dragPh += .8f * blk;
            if (dragPh >= 1) dragPh -= 1;
            static const float st[6] = {0, -.3f, -1, .5f, -.6f, .8f};
            drag = .25f * s.bDrag * st[int(dragPh * 6) % 6];
        }
        const float pitch = std::pow(2.f, logP + drag);
        look.pitch = pitch;

        // ---- the combs ------------------------------------------------------------------------------------------------
        const float pol = clampf(s.s.polarity, 0.f, 1.f);
        const float wp = std::max(0.f, std::cos(pol * kPi * .5f)), wn = std::sin(pol * kPi * .5f);
        const float smooth = first ? 1.f : 1.f - std::exp(-blk / .015f);
        float wet[2][kChunk] = {}, last[2][kChunk] = {};
        float lastG = 0;
        const float stuck = clampf(s.bStuck, 0.f, 1.f), bleed = clampf(s.bBleed, 0.f, 1.f), swap = clampf(s.bSwap, 0.f, 1.f);
        const float holdT = s.hold ? 1.f : 0.f;
        holdG = first ? holdT : holdG + clampf(holdT - holdG, -blk / .02f, blk / .02f);
        const float wpNow = first ? wp : polP, wnNow = first ? wn : polN;       // ramped over the chunk
        polP += smooth * (wp - polP); polN += smooth * (wn - polN);
        if (first) { polP = wp; polN = wn; }
        for (int k = 0; k < kCombs; k++) {
            // swapped: the comb takes another comb's note
            static const int other[kCombs] = {5, 3, 7, 1, 6, 0, 4, 2};
            const float semis = lerp(s.s.iv[k], s.s.iv[other[k]], swap);
            semi[k] += smooth * (semis - semi[k]);
            const float f = combHz(pitch, semi[k]);
            const float t60 = clampf(s.s.dc[k] * s.decayMul, .05f, 5.f);
            look.hz[k] = f;
            look.t60[k] = t60;
            float g = std::pow(10.f, -3.f / (f * t60));                   // one trip = 1 / f seconds
            if (k == 2 && stuck > 0) g = lerp(g, .99995f, stuck);
            g = lerp(g, 1.f, holdG);                                      // Hold: the ring goes round and round
            const float ink = std::sqrt(std::max(0.f, 1.f - std::min(g, .999f) * std::min(g, .999f))) * (1.f - holdG);
            if (first) { gain[k] = clampf(s.s.lv[k], 0.f, 1.f); fbk[k] = g; inK[k] = ink; }
            const float gain0 = gain[k], fbk0 = fbk[k], ink0 = inK[k];
            gain[k] += smooth * (clampf(s.s.lv[k], 0.f, 1.f) - gain[k]);
            fbk[k] += smooth * (g - fbk[k]);
            inK[k] += smooth * (ink - inK[k]);
            const float pan = clampf(s.width, 0.f, 1.f) * ((k & 1) ? 1.f : -1.f) * (.45f + .55f * float(k) / (kCombs - 1));
            float pg[2] = {1.f - std::max(0.f, pan), 1.f + std::min(0.f, pan)};
            if (first) { panG[k][0] = pg[0]; panG[k][1] = pg[1]; }
            const float D = fs / f, w0 = 6.2831853f / D;                  // the note in radians a sample
            const int N = std::max(1, int(D - .5f));
            const float d = clampf(D - float(N), .1f, 2.f);
            float cur[2][kChunk] = {};
            for (int p = 0; p < 2; p++) {
                const float ww = p ? w0 * .5f : w0;                       // minus feedback rings an octave down
                const float eta = std::sin((1.f - d) * ww * .5f) / std::sin((1.f + d) * ww * .5f);
                const float sign = p ? -1.f : 1.f;
                const float pw0 = p ? wnNow : wpNow, pw1 = p ? polN : polP;
                const int oN = first ? N : lastN[k][p];
                const float oEta = first ? eta : lastEta[k][p];
                const bool moved = oN != N || oEta != eta;
                lastN[k][p] = N; lastEta[k][p] = eta;
                for (int c = 0; c < 2; c++) {
                    float* b = line[k][p][c].data();
                    float z = ap[k][p][c], z2 = 0;
                    if (moved)                                            // the new length, warmed up on what is already there
                        for (int i = -8; i < 0; i++) z2 = eta * (b[(w + i - N) & mask] - z2) + b[(w + i - N - 1) & mask];
                    for (int i = 0; i < n; i++) {
                        const int at = (w + i) & mask;
                        const float t = float(i + 1) / n;
                        z = oEta * (b[(at - oN) & mask] - z) + b[(at - oN - 1) & mask];
                        float read = z;
                        if (moved) { z2 = eta * (b[(at - N) & mask] - z2) + b[(at - N - 1) & mask]; read = lerp(z, z2, t); }
                        float v = x[c][i] * lerp(ink0, inK[k], t) * eng[i] + sign * lerp(fbk0, fbk[k], t) * read;
                        if (bleed > 0) v += last[c][i] * bleed * .5f * (1.f - lastG);
                        if (std::fabs(v) < 1e-15f) v = 0;
                        b[at] = v;
                        cur[c][i] += read * lerp(pw0, pw1, t);          // the ring, not the direct sound
                    }
                    if (moved) z = z2;
                    ap[k][p][c] = std::fabs(z) < 1e-15f ? 0.f : z;
                }
            }
            for (int c = 0; c < 2; c++) {
                const float a0 = gain0 * panG[k][c] * .6f, a1 = gain[k] * pg[c] * .6f;
                for (int i = 0; i < n; i++) wet[c][i] += cur[c][i] * lerp(a0, a1, float(i + 1) / n);
                panG[k][c] = pg[c];
            }
            std::memcpy(last, cur, sizeof(cur));
            lastG = std::min(fbk[k], .9999f);
        }
        w = (w + n) & mask;

        flatten(s, wet, n);

        // ---- level match: the wet is brought towards the input's loudness; it holds while the input rests -------------
        float wp2 = 0;
        for (int i = 0; i < n; i++) wp2 += wet[0][i] * wet[0][i] + wet[1][i] * wet[1][i];
        wp2 /= 2.f * n;
        // Both are averaged over about a second, gaps and ringing included, so a ring that fills the gaps counts too.
        inPk = std::max(pw, inPk * std::exp(-blk / .25f));
        const bool heard = inPk > 1e-6f && pw > .08f * inPk;
        quietFor = heard ? 0.f : quietFor + blk;
        if (quietFor < .8f && inPk > 1e-7f) {
            seen += blk;
            const float k = std::max(1.f - std::exp(-blk / 1.2f), blk / (seen + blk));
            inPow += k * (pw - inPow);
            wetPow += k * (wp2 - wetPow);
        }
        const bool active = heard;                          // the gain only moves while something is coming in
        const float m0 = matchG;
        const float matchT = inPow > 1e-9f && wetPow > 1e-9f ? clampf(std::sqrt(inPow / wetPow), .03f, 4.f) : 1.f;
        const float mk = 1.f - std::exp(-blk / (matchT < matchG ? .03f : .25f));
        if (active) matchG += mk * (matchT - matchG);      // held in the tails, so a ring falls as it was set
        if (holdG > 0) matchG = m0;
        look.match = matchG;

        // ---- mix ------------------------------------------------------------------------------------------------------
        const float m = clampf(s.mix, 0.f, 1.f);
        const float mid = 1.f - .11f * std::sin(m * kPi);         // -1 dB half way (dry and ring together), nothing at the ends
        const float wetT = .89f * mid * (m >= 1 ? 1.f : std::sin(m * kPi * .5f)), dryT = m >= 1 ? 0.f : mid * std::cos(m * kPi * .5f);
        if (first) { dryG = dryT; wetG = wetT; lvl = s.level; starve = s.bStarve; }
        const float dry0 = dryG, wet0 = wetG, lvl0 = lvl, st0 = starve;
        const float ms = 1.f - std::exp(-blk / .008f);
        dryG += ms * (dryT - dryG); wetG += ms * (wetT - wetG); lvl += ms * (s.level - lvl); starve += ms * (s.bStarve - starve);
        const float tt = s.tails ? 1.f : 0.f, tail0 = tailS;
        tailS += clampf(tt - tailS, -blk / .01f, blk / .01f);
        float* out[2] = {outL, outR};
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < n; i++) {
                const float t = float(i + 1) / n, e = eng[i];
                float v = wet[c][i] * lerp(m0, matchG, t);
                const float sv = lerp(st0, starve, t);
                if (sv > 0) {                                   // a sagging supply: quiet ends gate off, loud ones fold flat
                    const float q = v * (1.f + 9.f * sv), a = std::fabs(q);
                    const float crush = q / (1.f + a) * .35f * clampf((a - .12f * sv) * 12.f, 0.f, 1.f);
                    v = lerp(v, crush, std::min(1.f, sv * 1.5f));
                }
                v = outCeiling(v * lerp(wet0, wetG, t) * lerp(lvl0, lvl, t));
                const float wg = lerp(e, 1.f, lerp(tail0, tailS, t));        // tails: the ring dies away when switched off
                const float dg = lerp(1.f, lerp(dry0, dryG, t) * lerp(lvl0, lvl, t), e);
                if (e <= 0 && wg <= 0) out[c][i] = dry[c][i];                // off: the input, bit for bit
                else out[c][i] = outCeiling((std::isfinite(dry[c][i]) ? clampf(dry[c][i], -4.f, 4.f) * dg : 0.f) + v * wg);
            }
        first = false;
    }

private:
    float noise() { rnd ^= rnd << 13; rnd ^= rnd >> 17; rnd ^= rnd << 5; return float(rnd >> 8) * 5.9604645e-8f; }

    // Grit: two overlapping 24 ms grains read a little way back, each from its own random spot up to Spray.
    void grit(const Settings& s, float (&x)[2][kChunk], int n)
    {
        const float amt = clampf(s.s.grit, 0.f, 1.f), jam = clampf(s.bJam, 0.f, 1.f);
        const float target = std::max(amt, jam);
        if (first) gritG = target;
        const float g0 = gritG;
        gritG += clampf(target - gritG, -n / (.03f * fs), n / (.03f * fs));
        const int len = int(.024f * fs) & ~1;
        const float spray = clampf(s.s.spray, 0.f, .1f) * fs;
        for (int i = 0; i < n; i++) {
            ring[0][size_t((gw + i) & gmask)] = x[0][i];
            ring[1][size_t((gw + i) & gmask)] = x[1][i];
        }
        if (gritG > 0 || g0 > 0) {
            for (int i = 0; i < n; i++) {
                float sum[2] = {0, 0};
                for (int v = 0; v < 2; v++) {
                    if (grainAt[v] < 0) grainAt[v] = len / 2;             // the second grain starts half a grain on
                    if (grainAt[v] >= len) {
                        grainAt[v] = 0;
                        if (!(jam > 0 && noise() < .92f * jam)) off[v] = int(noise() * spray);   // jammed: the same spot again
                    }
                    const float s_ = std::sin(kPi * (grainAt[v] + .5f) / len), h = s_ * s_;
                    const int at = (gw + i - off[v]) & gmask;
                    sum[0] += ring[0][size_t(at)] * h;
                    sum[1] += ring[1][size_t(at)] * h;
                    grainAt[v]++;
                }
                const float a = lerp(g0, gritG, float(i + 1) / n);
                x[0][i] = lerp(x[0][i], sum[0], a);
                x[1][i] = lerp(x[1][i], sum[1], a);
            }
        }
        gw = (gw + n) & gmask;
    }

    // Flatten: quiet is lifted and loud is pushed down towards one level, as far as Amount says. Capped at +30 dB and
    // closed below -70 dB, so silence stays silent.
    void flatten(const Settings& s, float (&wet)[2][kChunk], int n)
    {
        const float amt = clampf(s.s.flatten, 0.f, 1.f);
        if (first) flatAmt = amt;
        flatAmt += clampf(amt - flatAmt, -n / (.05f * fs), n / (.05f * fs));
        const float rel = 1.f - std::exp(-1.f / (clampf(s.s.time, .01f, 2.f) * fs));
        const float att = 1.f - std::exp(-1.f / (.002f * fs));
        for (int at = 0; at < n;) {
            const int m = std::min(16, n - at);
            for (int i = at; i < at + m; i++) {
                const float p = std::max(std::fabs(wet[0][i]), std::fabs(wet[1][i]));
                env += (p > env ? att : rel) * (p - env);
            }
            if (env < 1e-12f) env = 0;
            float g = 1;
            if (flatAmt > 0) {
                const float lift = clampf(std::pow(.2f / (env + 1e-6f), flatAmt), .08f, 31.6f);
                const float gate = clampf(env / 3e-4f, 0.f, 1.f);
                g = lerp(std::min(1.f, lift), lift, gate * gate);
            }
            const float g0 = flatG;
            flatG += (g < flatG ? .7f : .2f) * (g - flatG);
            for (int i = 0; i < m; i++) {
                const float a = lerp(g0, flatG, float(i + 1) / m);
                wet[0][at + i] *= a; wet[1][at + i] *= a;
            }
            at += m;
        }
        look.flatGain = flatG;
    }

    float fs = 44100;
    std::vector<float> line[kCombs][2][2], ring[2];
    float ap[kCombs][2][2] = {};
    float semi[kCombs] = {}, gain[kCombs] = {}, fbk[kCombs] = {}, inK[kCombs] = {}, panG[kCombs][2] = {}, lastEta[kCombs][2] = {}, polP = 1, polN = 0;
    int lastN[kCombs][2] = {};
    int mask = 0, gmask = 0, w = 0, gw = 0, grainAt[2] = {0, -1}, off[2] = {0, 0};
    bool first = true;
    float engG = -1, logP = 0, goalP = 0, rateP = 0, dragPh = 0, holdG = 0, gritG = 0, flatAmt = 0, flatG = 1, env = 0;
    float inPow = 0, wetPow = 0, seen = 0, quietFor = 1, inPk = 0, matchG = 1, dryG = 0, wetG = 0, lvl = 1, starve = 0, tailS = 0;
    float dcx[2] = {}, dcy[2] = {}, lc[2] = {};
    uint32_t rnd = 1;
};

}  // namespace hv
