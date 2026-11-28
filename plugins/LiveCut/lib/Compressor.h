/*
 This file is part of Livecut (DPF port).

 Single-band, stereo-linked feed-forward compressor for the master bus.

 Peak detector on the louder channel, a 6 dB soft knee, and attack / release applied to the
 gain reduction itself (in dB), so it pumps musically rather than following every cycle.

 Livecut can be redistributed and/or modified under the terms of the
 GNU General Public License, as published by the Free Software Foundation;
 either version 2 of the License, or (at your option) any later version.
 */

#ifndef LIVECUT_COMPRESSOR_H
#define LIVECUT_COMPRESSOR_H

#include <algorithm>
#include <cmath>

class Compressor
{
public:
    void setSampleRate(double sampleRate)
    {
        sr = sampleRate > 0.0 ? sampleRate : 44100.0;
        lastAtt = lastRel = -1.f;
        setParams(thr, ratio, attMs, relMs);
        reset();
    }

    void reset() { grDb = 0.f; }

    void setParams(float thresholdDb, float ratio_, float attackMs, float releaseMs)
    {
        thr = thresholdDb;
        ratio = std::max(1.f, ratio_);
        attMs = attackMs;
        relMs = releaseMs;
        if (attMs != lastAtt) { lastAtt = attMs; att = coef(attMs); }
        if (relMs != lastRel) { lastRel = relMs; rel = coef(relMs); }
    }

    // current gain reduction in dB (positive = turned down)
    float reductionDb() const { return grDb; }

    inline void process(float& l, float& r)
    {
        const float pk = std::max(std::fabs(l), std::fabs(r));
        const float lvl = pk > 1e-6f ? 20.f * std::log10(pk) : -120.f;
        // static curve with a 6 dB soft knee
        const float knee = 6.f, over = lvl - thr, slope = 1.f - 1.f / ratio;
        float target = 0.f;
        if (over >= knee * 0.5f)
            target = over * slope;
        else if (over > -knee * 0.5f)
        {
            const float k = over + knee * 0.5f;
            target = slope * k * k / (2.f * knee);
        }
        grDb += (target > grDb ? att : rel) * (target - grDb);
        const float g = std::pow(10.f, -grDb / 20.f);
        l *= g;
        r *= g;
    }

private:
    float coef(float ms) const { return 1.f - std::exp(-1.f / (std::max(0.05f, ms) * 0.001f * static_cast<float>(sr))); }

    double sr = 44100.0;
    float thr = -18.f, ratio = 4.f, attMs = 10.f, relMs = 150.f;
    float att = 0.01f, rel = 0.001f, lastAtt = -1.f, lastRel = -1.f;
    float grDb = 0.f;
};

#endif
