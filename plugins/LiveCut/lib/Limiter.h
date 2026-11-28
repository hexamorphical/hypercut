/*
 This file is part of Livecut (DPF port).

 Stereo-linked lookahead peak limiter.

 Gain computer: the gain needed to keep each sample under the ceiling goes
 through a sliding-window minimum and then a box filter of the same length.
 With the audio delayed by (window - 1) samples, this guarantees the gain has
 fully reached its target by the time the peak comes out, with a smooth
 attack and no overshoot. Release is a one-pole recovery.

 Characters (setMode): the same lookahead delay runs in every mode, so the
 latency never changes when the character does.
   Limiter        - the lookahead gain reduction above.
   Soft Clip      - linear up to a knee, then a tanh shoulder into the ceiling.
   Hard Clip      - flat-tops everything above the ceiling.
   Transient Clip - a fast/slow envelope detector (run on the undelayed input, so it
                    sees each hit a lookahead early) splits the signal: the body is
                    soft clipped for density, the transients go through the lookahead
                    gain reduction instead, so their attack is turned down, not squared off.
   Saturate       - ceiling * tanh(x / ceiling): rounds the whole signal, not only peaks.
 None of them can exceed the ceiling.

 Livecut can be redistributed and/or modified under the terms of the
 GNU General Public License, as published by the Free Software Foundation;
 either version 2 of the License, or (at your option) any later version.
 */

#ifndef LIVECUT_LIMITER_H
#define LIVECUT_LIMITER_H

#include <algorithm>
#include <cmath>
#include <vector>

class Limiter
{
public:
    // lookahead in seconds; returns latency in samples
    unsigned setup(double sampleRate, double lookahead = 0.0015)
    {
        sr = sampleRate;
        delay = std::max<unsigned>(1u, static_cast<unsigned>(sr * lookahead));
        window = delay + 1;
        bufL.assign(delay, 0.f);
        bufR.assign(delay, 0.f);
        bufT.assign(delay, 0.f);
        gainReq.assign(window, 1.f);
        boxBuf.assign(window, 1.f);
        reset();
        setRelease(releaseMs);
        return delay;
    }

    void reset()
    {
        std::fill(bufL.begin(), bufL.end(), 0.f);
        std::fill(bufR.begin(), bufR.end(), 0.f);
        std::fill(bufT.begin(), bufT.end(), 0.f);
        std::fill(gainReq.begin(), gainReq.end(), 1.f);
        std::fill(boxBuf.begin(), boxBuf.end(), 1.f);
        boxSum = static_cast<double>(window);
        env = 1.f;
        outGain = 1.f;
        fastEnv = slowEnv = 0.f;
        trans = 0.f;
        dpos = wpos = 0;
    }

    unsigned latency() const { return delay; }

    void setCeilingDb(float db) { ceiling = std::pow(10.f, db / 20.f); }

    void setRelease(float ms)
    {
        releaseMs = ms;
        relCoef = 1.f - std::exp(-1.f / (std::max(1.f, ms) * 0.001f * static_cast<float>(sr)));
        const float fs = static_cast<float>(sr);
        fastAtt = 1.f - std::exp(-1.f / (0.0002f * fs));
        fastRel = 1.f - std::exp(-1.f / (0.008f * fs));
        slowAtt = 1.f - std::exp(-1.f / (0.012f * fs));
        slowRel = 1.f - std::exp(-1.f / (0.120f * fs));
        transRel = 1.f - std::exp(-1.f / (0.020f * fs));
    }

    enum Mode { kLimit = 0, kSoftClip, kHardClip, kTransientClip, kSaturate, kModeCount };
    void setMode(int m)
    {
        const int nm = std::max(0, std::min(static_cast<int>(kModeCount) - 1, m));
        if (nm == mode)
            return;
        mode = nm;
        // gain riding only exists in the limiter modes: start the new one from no reduction
        std::fill(gainReq.begin(), gainReq.end(), 1.f);
        std::fill(boxBuf.begin(), boxBuf.end(), 1.f);
        boxSum = static_cast<double>(window);
        env = 1.f;
    }
    int getMode() const { return mode; }

    void setEnabled(bool on) { enabled = on; }

    // current gain (linear, 1 = no reduction); for the clippers, output / input peak of the last sample
    float gain() const { return outGain; }

    inline void tick(float& l, float& r)
    {
        // ---- gain computer on the incoming (undelayed) signal ----
        const float peak = std::max(std::fabs(l), std::fabs(r));
        float g = 1.f;
        float t = 0.f;
        if (enabled && mode == kTransientClip)
        {
            // transient amount: how far the fast envelope jumps above the slow one
            fastEnv += (peak > fastEnv ? fastAtt : fastRel) * (peak - fastEnv);
            slowEnv += (peak > slowEnv ? slowAtt : slowRel) * (peak - slowEnv);
            const float target = std::max(0.f, std::min(1.f, 1.5f * (fastEnv / (slowEnv + 1e-6f) - 1.f)));
            trans = target > trans ? target : trans + transRel * (target - trans);
            t = trans;
            // only the transient share is gain-reduced; the body goes to the clipper
            if (peak > ceiling)
                g = 1.f - t * (1.f - ceiling / peak);
        }
        else if (enabled && mode == kLimit && peak > ceiling)
            g = ceiling / peak;

        gainReq[wpos] = g;
        float mn = 1.f;
        for (unsigned i = 0; i < window; ++i)
            mn = std::min(mn, gainReq[i]);

        boxSum += static_cast<double>(mn) - static_cast<double>(boxBuf[wpos]);
        boxBuf[wpos] = mn;
        if (++wpos >= window)
        {
            wpos = 0;
            // re-sum once per window to stop floating point drift
            double s = 0.0;
            for (unsigned i = 0; i < window; ++i)
                s += boxBuf[i];
            boxSum = s;
        }
        const float smoothed = static_cast<float>(boxSum / window);

        if (smoothed < env)
            env = smoothed;
        else
            env += relCoef * (smoothed - env);

        // ---- delay line ----
        const float dl = bufL[dpos], dr = bufR[dpos], dt = bufT[dpos];
        bufL[dpos] = l;
        bufR[dpos] = r;
        bufT[dpos] = t;
        if (++dpos >= delay)
            dpos = 0;

        if (! enabled)
        {
            l = dl;
            r = dr;
            outGain = 1.f;
            return;
        }

        switch (mode)
        {
        case kLimit:
        default:
            l = hardClip(dl * env);
            r = hardClip(dr * env);
            break;
        case kSoftClip:
            l = softClip(dl);
            r = softClip(dr);
            break;
        case kHardClip:
            l = hardClip(dl);
            r = hardClip(dr);
            break;
        case kTransientClip:
            // a mix of two signals that each stay under the ceiling stays under it too
            l = hardClip(dt * (dl * env) + (1.f - dt) * softClip(dl));
            r = hardClip(dt * (dr * env) + (1.f - dt) * softClip(dr));
            break;
        case kSaturate:
            l = ceiling * std::tanh(dl / ceiling);
            r = ceiling * std::tanh(dr / ceiling);
            break;
        }

        const float pin = std::max(std::fabs(dl), std::fabs(dr));
        const float pout = std::max(std::fabs(l), std::fabs(r));
        outGain = mode == kLimit ? env : (pin > 1e-6f ? std::min(1.f, pout / pin) : 1.f);
    }

private:
    inline float hardClip(float x) const { return std::max(-ceiling, std::min(ceiling, x)); }

    // linear up to the knee (half the ceiling), then a tanh shoulder that only reaches the ceiling
    inline float softClip(float x) const
    {
        const float knee = 0.5f * ceiling;
        const float a = std::fabs(x);
        if (a <= knee)
            return x;
        const float span = ceiling - knee;
        const float y = knee + span * std::tanh((a - knee) / span);
        return x < 0.f ? -y : y;
    }

    double sr = 44100.0;
    unsigned delay = 1, window = 2;
    unsigned dpos = 0, wpos = 0;
    std::vector<float> bufL, bufR, bufT, gainReq, boxBuf;
    double boxSum = 0.0;
    float env = 1.f;
    float ceiling = 1.f;
    float releaseMs = 120.f;
    float relCoef = 0.001f;
    bool enabled = true;
    int mode = kLimit;
    float outGain = 1.f;
    // transient detector (Transient Clip)
    float fastEnv = 0.f, slowEnv = 0.f, trans = 0.f;
    float fastAtt = 0.1f, fastRel = 0.01f, slowAtt = 0.01f, slowRel = 0.001f, transRel = 0.001f;
};

#endif
