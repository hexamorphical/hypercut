/*
 This file is part of Livecut (DPF port).

 OTT-style three-band upward / downward compressor for the master bus.

 Bands are split with 4th-order Linkwitz-Riley crossovers (two cascaded Butterworth
 sections) at 88 Hz and 2.5 kHz. The low band also runs through the 2.5 kHz LR4 allpass,
 so the three bands sum back to a flat (allpass) response when nothing is compressed.

 Each band has a stereo-linked peak detector and a gain computer that pushes levels toward
 a window between two thresholds: above the downward threshold it compresses down (very
 high ratio at full DOWNWARD), below the upward threshold it lifts the signal (about 1:4 at
 full UPWARD, capped, and faded out near silence so the noise floor is not pumped up). A
 fixed make-up per band keeps loud material at roughly the same level, so DEPTH works as a
 dry/wet blend without a big jump in loudness. TIME scales every attack and release.

 Livecut can be redistributed and/or modified under the terms of the
 GNU General Public License, as published by the Free Software Foundation;
 either version 2 of the License, or (at your option) any later version.
 */

#ifndef LIVECUT_MULTIBAND_H
#define LIVECUT_MULTIBAND_H

#include <algorithm>
#include <cmath>

class Multiband
{
public:
    static constexpr int kBands = 3;

    void setSampleRate(double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        for (int c = 0; c < 2; ++c)
        {
            lp1[c][0].lowpass(88.0, sr);   lp1[c][1].lowpass(88.0, sr);
            hp1[c][0].highpass(88.0, sr);  hp1[c][1].highpass(88.0, sr);
            lp2[c][0].lowpass(2500.0, sr); lp2[c][1].lowpass(2500.0, sr);
            hp2[c][0].highpass(2500.0, sr); hp2[c][1].highpass(2500.0, sr);
            apl[c][0].lowpass(2500.0, sr); apl[c][1].lowpass(2500.0, sr);
            aph[c][0].highpass(2500.0, sr); aph[c][1].highpass(2500.0, sr);
        }
        lastTime = -1.f;
        setParams(depth, timeAmt, upAmt, downAmt, bandDb, inDb, outDb);
        reset();
    }

    void reset()
    {
        for (int c = 0; c < 2; ++c)
            for (int k = 0; k < 2; ++k)
            {
                lp1[c][k].reset(); hp1[c][k].reset(); lp2[c][k].reset();
                hp2[c][k].reset(); apl[c][k].reset(); aph[c][k].reset();
            }
        for (int b = 0; b < kBands; ++b)
        {
            env[b] = 0.f;
            gainDb[b] = 0.f;
        }
    }

    // depth / time / up / down 0..1; band gains, in and out in dB
    void setParams(float depth_, float time_, float up_, float down_, const float* bandGainDb, float inGainDb, float outGainDb)
    {
        depth = clamp01(depth_);
        timeAmt = clamp01(time_);
        upAmt = clamp01(up_);
        downAmt = clamp01(down_);
        for (int b = 0; b < kBands; ++b)
        {
            bandDb[b] = bandGainDb[b];
            bandLin[b] = dbToLin(bandGainDb[b]);
        }
        inDb = inGainDb;
        outDb = outGainDb;
        inLin = dbToLin(inGainDb);
        outLin = dbToLin(outGainDb);

        if (timeAmt != lastTime)
        {
            lastTime = timeAmt;
            // TIME 0..1 scales the OTT band times by 0.1x .. 10x (1x in the middle)
            const float scale = std::pow(10.f, 2.f * (timeAmt - 0.5f));
            static const float attMs[kBands] = { 47.8f, 22.4f, 13.5f };
            static const float relMs[kBands] = { 282.f, 282.f, 132.f };
            for (int b = 0; b < kBands; ++b)
            {
                att[b] = coef(attMs[b] * scale);
                rel[b] = coef(relMs[b] * scale);
            }
        }
    }

    // level the detector sees in a band (dBFS) and the compression gain it applies (dB, + = lifted)
    float bandLevelDb(int b) const { return env[b] > 1e-6f ? 20.f * std::log10(env[b]) : -120.f; }
    float bandGainDb(int b) const  { return gainDb[b]; }
    static float upThresholdDb(int b)   { static const float t[kBands] = { -40.8f, -41.8f, -40.8f }; return t[b]; }
    static float downThresholdDb(int b) { static const float t[kBands] = { -33.8f, -30.2f, -35.5f }; return t[b]; }

    inline void process(float& l, float& r)
    {
        const float xl = l * inLin, xr = r * inLin;
        float band[kBands][2];
        split(0, xl, band[0][0], band[1][0], band[2][0]);
        split(1, xr, band[0][1], band[1][1], band[2][1]);
        // The dry side of DEPTH is the bands summed back untouched (and without the input gain): it carries
        // the same crossover phase shift as the wet side. Blending against the raw input instead would comb
        // filter, with deep notches at the crossover frequencies whenever DEPTH is below 100 %.
        const float invIn = 1.f / inLin;
        const float dl = (band[0][0] + band[1][0] + band[2][0]) * invIn;
        const float dr = (band[0][1] + band[1][1] + band[2][1]) * invIn;

        float ol = 0.f, orr = 0.f;
        const float sd = downAmt * (1.f - 1.f / 66.7f); // downward slope: ~66:1 at full
        const float su = upAmt * (1.f - 1.f / 4.17f);   // upward slope: ~1:4 at full
        for (int b = 0; b < kBands; ++b)
        {
            const float pk = std::max(std::fabs(band[b][0]), std::fabs(band[b][1]));
            env[b] += (pk > env[b] ? att[b] : rel[b]) * (pk - env[b]);
            const float lvl = env[b] > 1e-6f ? 20.f * std::log10(env[b]) : -120.f;

            float g = 0.f;
            const float td = downThresholdDb(b), tu = upThresholdDb(b);
            if (lvl > td)
                g -= (lvl - td) * sd;
            else if (lvl < tu)
            {
                // fade the lift out between -80 and -70 dBFS so silence stays silent
                const float floorFade = std::max(0.f, std::min(1.f, (lvl + 80.f) / 10.f));
                g += std::min(24.f, (tu - lvl) * su) * floorFade;
            }
            gainDb[b] = g;
            const float makeup = -td * sd * 0.6f; // keeps loud material near its level
            const float lin = dbToLin(g + makeup) * bandLin[b];
            ol += band[b][0] * lin;
            orr += band[b][1] * lin;
        }
        ol *= outLin;
        orr *= outLin;
        l = dl + depth * (ol - dl);
        r = dr + depth * (orr - dr);
    }

private:
    struct Biquad
    {
        double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        void reset() { z1 = z2 = 0; }
        void lowpass(double f, double fs)  { design(f, fs, true); }
        void highpass(double f, double fs) { design(f, fs, false); }
        void design(double f, double fs, bool lp)
        {
            const double w = 2.0 * 3.14159265358979 * std::min(f, fs * 0.45) / fs;
            const double cw = std::cos(w), alpha = std::sin(w) / (2.0 * 0.70710678118);
            const double a0 = 1.0 + alpha;
            if (lp) { b0 = (1.0 - cw) * 0.5; b1 = 1.0 - cw; b2 = (1.0 - cw) * 0.5; }
            else    { b0 = (1.0 + cw) * 0.5; b1 = -(1.0 + cw); b2 = (1.0 + cw) * 0.5; }
            a1 = -2.0 * cw;
            a2 = 1.0 - alpha;
            b0 /= a0; b1 /= a0; b2 /= a0; a1 /= a0; a2 /= a0;
        }
        inline float tick(float x)
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return static_cast<float>(y);
        }
    };

    inline void split(int c, float x, float& lo, float& mid, float& hi)
    {
        float low = lp1[c][1].tick(lp1[c][0].tick(x));
        const float rest = hp1[c][1].tick(hp1[c][0].tick(x));
        mid = lp2[c][1].tick(lp2[c][0].tick(rest));
        hi = hp2[c][1].tick(hp2[c][0].tick(rest));
        // phase-match the low band to the 2.5 kHz split (LR4 allpass = LP + HP)
        lo = apl[c][1].tick(apl[c][0].tick(low)) + aph[c][1].tick(aph[c][0].tick(low));
    }

    float coef(float ms) const { return 1.f - std::exp(-1.f / (std::max(0.05f, ms) * 0.001f * static_cast<float>(sr))); }
    static float dbToLin(float db) { return std::pow(10.f, db / 20.f); }
    static float clamp01(float v) { return std::max(0.f, std::min(1.f, v)); }

    double sr = 44100.0;
    Biquad lp1[2][2], hp1[2][2], lp2[2][2], hp2[2][2], apl[2][2], aph[2][2];
    float env[kBands] {}, gainDb[kBands] {};
    float att[kBands] { 0.01f, 0.01f, 0.01f }, rel[kBands] { 0.001f, 0.001f, 0.001f };
    float depth = 1.f, timeAmt = 0.5f, upAmt = 1.f, downAmt = 1.f, lastTime = -1.f;
    float bandDb[kBands] {}, bandLin[kBands] { 1.f, 1.f, 1.f };
    float inDb = 0.f, outDb = 0.f, inLin = 1.f, outLin = 1.f;
};

#endif
