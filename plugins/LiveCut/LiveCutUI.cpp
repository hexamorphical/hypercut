/*
 This file is part of Livecut
 Copyright 2004 by Remy Muller.
 Adapted for DISTRHO Plugin Framework (DPF) by eventual-recluse.

 Livecut can be redistributed and/or modified under the terms of the
 GNU General Public License, as published by the Free Software Foundation;
 either version 2 of the License, or (at your option) any later version.

 Livecut is distributed in the hope that it will be useful,
 but WITHOUT ANY WARRANTY; without even the implied warranty of
 MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 GNU General Public License for more details.

 You should have received a copy of the GNU General Public License
 along with Livecut; if not, visit www.gnu.org/licenses or write to the
 Free Software Foundation, Inc., 59 Temple Place, Suite 330,
 Boston, MA 02111-1307 USA
 */

/*
   HyperCut user interface.

   Everything is custom drawn with the Dear ImGui draw list API; ImGui is only
   used for input handling (invisible buttons) and the theme popup.
   The layout is designed on a 1740 x 760 canvas and scaled uniformly; the
   visualiser row absorbs any extra height.
*/

#include <cstdint>
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <string>
#include <vector>
#include <random>
#include <cctype>
#include <cstdarg>
#include <cstdlib>
#include <dirent.h>
#include <sys/stat.h>
#ifdef _WIN32
# include <direct.h>
#endif

#include "DistrhoUI.hpp"
#include "DistrhoPluginInfo.h"
#include "LiveCutControls.hpp"
#include "LiveCutLang.hpp"
#include "LiveCutVis.hpp"
#include "Multiband.h"
#include "GateEnvelope.h"
#include "BlockKinds.h"
#include "NotoSansFonts.hpp"
#include "SpaceGroteskFont.hpp"

#include "DearImGui/imgui_internal.h"
#if defined(DGL_USE_GLES2) || defined(DGL_USE_GLES3) || defined(DGL_USE_OPENGL3)
# include "DearImGui/imgui_impl_opengl3.h"
#else
# include "DearImGui/imgui_impl_opengl2.h"
#endif

START_NAMESPACE_DISTRHO

// implemented in LiveCut.cpp (same binary, direct access)
LiveCutVis::State* getLiveCutVisState(void* pluginInstance);

// --------------------------------------------------------------------------------------------------------------------
// Design constants

static constexpr float kBaseW = 1740.f;
static constexpr float kBaseH = 872.f; // 760 before the master rack row (+100 rack, +12 gap)
static constexpr float kMinW  = 1264.f;
static constexpr float kMinH  = 680.f;

// --------------------------------------------------------------------------------------------------------------------
// Colour helpers

static inline ImVec4 hex(uint32_t rgb, float a = 1.f)
{
    return ImVec4(((rgb >> 16) & 0xff) / 255.f, ((rgb >> 8) & 0xff) / 255.f, (rgb & 0xff) / 255.f, a);
}

static inline ImVec4 mix(const ImVec4& a, const ImVec4& b, float t)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

static inline ImVec4 withA(const ImVec4& c, float a)
{
    return ImVec4(c.x, c.y, c.z, a);
}

// The six-colour spectrum of the logo.
// Used only by the HyperCut logo mark and the "Cut" part of the wordmark.
static const ImVec4 kLogoRainbow[6] = {
    hex(0xE65755), // red
    hex(0xF08B40), // orange
    hex(0xF3C65D), // yellow
    hex(0x7BB78B), // green
    hex(0x4B98C5), // blue
    hex(0xB85EBA), // violet
};
static constexpr int kLogoRainbowCount = static_cast<int>(sizeof(kLogoRainbow) / sizeof(kLogoRainbow[0]));

static inline ImU32 U32(const ImVec4& c, float alphaMul = 1.f)
{
    return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, c.w * alphaMul));
}

// Samples the website's six-stop --rainbow at t in [0, 1], so the wordmark gets the
// same full sweep as the hero text instead of stopping after five flat colours.
static inline ImVec4 logoGradientAt(float t)
{
    t = std::max(0.f, std::min(1.f, t)) * (kLogoRainbowCount - 1);
    const int i = std::min(kLogoRainbowCount - 2, static_cast<int>(t));
    return mix(kLogoRainbow[i], kLogoRainbow[i + 1], t - static_cast<float>(i));
}

// --------------------------------------------------------------------------------------------------------------------
// Themes

struct ThemeDef {
    const char* name;
    uint32_t a, b, c;      // dark mode accents (gradient start, gradient end, highlight)
    uint32_t la, lb, lc;   // light mode accents
    bool darkOnAccent;     // dark text on accent fills (for pale colours in dark mode)
    const uint32_t* stripes; // the palette's colours in order, for the selector dots
    int stripeLen;
};

// The colours of each palette in order, drawn as a row of dots in the theme selector
// (short palettes are interpolated to >= 5 dots).
static const uint32_t kStripesSpectrum[]  = { 0xE65755, 0xF08B40, 0xF3C65D, 0x7BB78B, 0x4B98C5, 0xB85EBA };
static const uint32_t kStripesSunset[]    = { 0xE66562, 0xFEF2F1, 0xEF8C41, 0xE9B968, 0xB85BB8, 0xD7A8CD, 0x852D6F };
static const uint32_t kStripesCandy[]     = { 0xFDF5F5, 0xF4D0CA, 0x95C8E4, 0xAAC3D5, 0xD6D4DC };
static const uint32_t kStripesTwilight[]  = { 0x3259BA, 0xD4B5F1, 0xE6498A };
static const uint32_t kStripesSaffron[]   = { 0xFDF5F3, 0xF4C75C, 0xB65DB8, 0x342B32 };
static const uint32_t kStripesOrchid[]    = { 0x7BB88C, 0xFCF7F8, 0xB95DBB };
static const uint32_t kStripesArcade[]    = { 0xE54C7F, 0xF3C65D, 0x65B1E5 };
static const uint32_t kStripesMarigold[]  = { 0xF4C75C, 0xB85BB8, 0xFDF5F5, 0xB85BB8, 0xF4C75C };
static const uint32_t kStripesNebula[]    = { 0xE6879A, 0xFDF5F3, 0xB059B2, 0x342B32, 0x3359B5 };
static const uint32_t kStripesMint[]      = { 0x4C9E6B, 0x8EC69D, 0xFDFEFD, 0xB8B3B7, 0x2F2B35 };
static const uint32_t kStripesGraphite[]  = { 0x2F2B35, 0xB8B3B7, 0xFAF7F9, 0xB75CB8 };
static const uint32_t kStripesLagoon[]    = { 0xE44B88, 0x65ABA1, 0x4A98C6 };
static const uint32_t kStripesFern[]      = { 0xFEFEFE, 0x78B58A, 0x322A30 };
static const uint32_t kStripesBlossom[]   = { 0xBA5ABC, 0xF9DAEE, 0xD4A5CD };
static const uint32_t kStripesAmber[]     = { 0x97693E, 0xEE9740, 0xF3C961, 0xF6D994, 0xFEFAF5, 0xB8B3B7, 0x362E31 };
static const uint32_t kStripesSage[]      = { 0x342B32, 0xB8B3B7, 0xFDFEFD, 0x7BB88C, 0xFDFEFD, 0xB8B3B7, 0x342B32 };

// Accent colours of each theme; Spectrum (the logo's six colours) is the default.
// Light-mode variants are darkened versions of the same colours so they stay legible on white.
static const ThemeDef kThemes[] = {
    { "Spectrum", 0xE65755, 0x7BB78B, 0x4B98C5,   0xBB1E1B, 0x3B9B55, 0x3479A2,   false, kStripesSpectrum, 6 }, // the logo's colours (default)
    { "Sunset",   0xE66562, 0xEF8C41, 0xB85BB8,   0xB9211D, 0xC65F11, 0x9B3B9B,   false, kStripesSunset,   7 },
    { "Candy",    0xF4D0CA, 0x95C8E4, 0xD6D4DC,   0xB13925, 0x2B7EAB, 0x6D6969,   true,  kStripesCandy,    5 },
    { "Twilight", 0x3259BA, 0xD4B5F1, 0xE6498A,   0x2D51A9, 0x6E22B4, 0xBC1A5D,   false, kStripesTwilight, 3 },
    { "Saffron",  0xF4C75C, 0xB65DB8, 0xFDF5F3,   0xC9910E, 0x993B9B, 0x6D6969,   true,  kStripesSaffron,  4 },
    { "Orchid",   0x7BB88C, 0xB95DBB, 0xFCF7F8,   0x3B9B56, 0x993B9B, 0x6D6969,   false, kStripesOrchid,   3 },
    { "Arcade",   0xE54C7F, 0xF3C65D, 0x65B1E5,   0xBB1B50, 0xC7900F, 0x1F79B7,   false, kStripesArcade,   3 },
    { "Marigold", 0xF4C75C, 0xB85BB8, 0xFDF5F5,   0xC9910E, 0x9B3B9B, 0x6D6969,   true,  kStripesMarigold, 5 },
    { "Nebula",   0xE6879A, 0xB059B2, 0x3359B5,   0xB12541, 0x993B9B, 0x2F52A7,   false, kStripesNebula,   5 },
    { "Mint",     0x79B78B, 0xA3D8B1, 0xD0D0D0,   0x3B9B57, 0x3B9B54, 0x6D6969,   true,  kStripesMint,     5 },
    { "Graphite", 0xB75CB8, 0xC0BBBE, 0xFAF7F9,   0x9A3B9B, 0x6D6969, 0x6D6969,   true,  kStripesGraphite, 4 },
    { "Lagoon",   0xE44B88, 0x65ABA1, 0x4A98C6,   0xBA1C5B, 0x3B9B8E, 0x3379A3,   false, kStripesLagoon,   3 },
    { "Fern",     0x78B58A, 0xB4D3BE, 0xFEFEFE,   0x3B9B57, 0x3B9B5A, 0x6D6969,   true,  kStripesFern,     3 },
    { "Blossom",  0xBA5ABC, 0xF9DAEE, 0xD4A5CD,   0x993B9B, 0xB81E82, 0x9B3B8D,   true,  kStripesBlossom,  3 },
    { "Amber",    0xA26B3A, 0xEE9740, 0xF3C961,   0x9E6838, 0xC56B12, 0xC7920F,   false, kStripesAmber,    7 },
    { "Sage",     0x79B88C, 0xB8B3B7, 0xF0EFF0,   0x3B9B58, 0x6D6969, 0x6D6969,   true,  kStripesSage,     7 },
};
static constexpr int kNumThemes = sizeof(kThemes) / sizeof(kThemes[0]);

// Master meter zones per theme (low < -12 dB, mid to -3 dB, high above), taken from each palette and
// ordered cool to hot. The meter is a black LCD in both modes, so one set serves light and dark.
static const uint32_t kMeterColors[][3] = {
    { 0x4BEA6A, 0xFFD43A, 0xFF4433 }, // Spectrum: classic green / yellow / red
    { 0xB85BB8, 0xEF8C41, 0xE66562 }, // Sunset
    { 0x95C8E4, 0xF4D0CA, 0xF28B9A }, // Candy
    { 0x6F8FE8, 0xD4B5F1, 0xE6498A }, // Twilight
    { 0xB65DB8, 0xF4C75C, 0xFDF5F3 }, // Saffron
    { 0x7BB88C, 0xB95DBB, 0xFCF7F8 }, // Orchid
    { 0x65B1E5, 0xF3C65D, 0xE54C7F }, // Arcade
    { 0xB85BB8, 0xF4C75C, 0xFDF5F5 }, // Marigold
    { 0x5A7FD6, 0xB059B2, 0xE6879A }, // Nebula
    { 0x4C9E6B, 0x8EC69D, 0xFDFEFD }, // Mint
    { 0xB8B3B7, 0xFAF7F9, 0xB75CB8 }, // Graphite
    { 0x4A98C6, 0x65ABA1, 0xE44B88 }, // Lagoon
    { 0x78B58A, 0xB4D3BE, 0xFEFEFE }, // Fern
    { 0xD4A5CD, 0xF9DAEE, 0xBA5ABC }, // Blossom
    { 0xB07A45, 0xEE9740, 0xF6D994 }, // Amber
    { 0x7BB88C, 0xB8B3B7, 0xFDFEFD }, // Sage
};
static_assert(sizeof(kMeterColors) / sizeof(kMeterColors[0]) == kNumThemes, "one meter colour set per theme");

struct Palette {
    bool dark;
    ImVec4 bgTop, bgBot, panelTop, panelBot, panelBorder, inset, insetBorder;
    ImVec4 text, textDim, textFaint, track, knobTop, knobBot, knobRim, shadow, onAccent;
    ImVec4 a, b, c, rec;
    ImVec4 gradStops[6];  // full sweep for the rainbow theme, otherwise { a, b }
    int numStops = 2;

    void build(int theme, bool isDark)
    {
        dark = isDark;
        const ThemeDef& t = kThemes[std::max(0, std::min(kNumThemes - 1, theme))];
        if (dark)
        {
            bgTop       = hex(0x151826);
            bgBot       = hex(0x0A0B11);
            panelTop    = hex(0x1A1E2D, 0.92f);
            panelBot    = hex(0x121521, 0.92f);
            panelBorder = hex(0xFFFFFF, 0.07f);
            inset       = hex(0x07080D, 0.75f);
            insetBorder = hex(0xFFFFFF, 0.05f);
            text        = hex(0xE9EBF3);
            textDim     = hex(0x8D94AA);
            textFaint   = hex(0x4A5068);
            track       = hex(0xFFFFFF, 0.08f);
            knobTop     = hex(0x30364C);
            knobBot     = hex(0x151826);
            knobRim     = hex(0xFFFFFF, 0.13f);
            shadow      = hex(0x000000, 0.55f);
            onAccent    = t.darkOnAccent ? hex(0x0B0C12) : hex(0xFFFFFF);
            a = hex(t.a); b = hex(t.b); c = hex(t.c);
            rec = hex(0xFF4D5E);
        }
        else
        {
            bgTop       = hex(0xF4F5F9);
            bgBot       = hex(0xE2E5EE);
            panelTop    = hex(0xFFFFFF, 0.96f);
            panelBot    = hex(0xF5F6FA, 0.96f);
            panelBorder = hex(0x141928, 0.09f);
            inset       = hex(0xE8EBF2, 1.f);
            insetBorder = hex(0x141928, 0.06f);
            text        = hex(0x161925);
            textDim     = hex(0x5F6780);
            textFaint   = hex(0xA6ADBF);
            track       = hex(0x141928, 0.10f);
            knobTop     = hex(0xFFFFFF);
            knobBot     = hex(0xD7DBE5);
            knobRim     = hex(0x000000, 0.10f);
            shadow      = hex(0x1E2840, 0.20f);
            onAccent    = hex(0xFFFFFF);
            a = hex(t.la); b = hex(t.lb); c = hex(t.lc);
            rec = hex(0xE11D48);
        }

        // Every skin gets six stops, exactly like the website's theme picker: Spectrum uses the logo's
        // six colours, the others interpolate their two accent colours across the ramp. The website
        // keeps these stops in both light and dark mode, so the controls do too.
        if (theme == 0)
        {
            for (int i = 0; i < 6; ++i) gradStops[i] = kLogoRainbow[i];
        }
        else
        {
            for (int i = 0; i < 6; ++i)
                gradStops[i] = mix(hex(t.a), hex(t.b), i / 5.f);
        }
        numStops = 6;
    }

    ImVec4 grad(float t) const
    {
        t = std::max(0.f, std::min(1.f, t));
        if (numStops < 2) return gradStops[0];
        const float u = t * static_cast<float>(numStops - 1);
        int i = static_cast<int>(u);
        if (i >= numStops - 1) i = numStops - 2;
        return mix(gradStops[i], gradStops[i + 1], u - static_cast<float>(i));
    }

    // distinct but harmonious colour for a block index
    ImVec4 blockColor(int index) const
    {
        if (index < 0)
            return textFaint;
        const float t = std::fmod(index * 0.381966f, 1.f); // golden-ratio walk over the gradient
        const ImVec4 g = (t < 0.5f) ? mix(a, b, t * 2.f) : mix(b, c, (t - 0.5f) * 2.f);
        return g;
    }
};

// --------------------------------------------------------------------------------------------------------------------
// Parameter mapping / formatting

enum MapType { kMapLin, kMapLog, kMapPow, kMapInt };
enum FmtType { kFmtPct, kFmtMs, kFmtHz, kFmtBits, kFmtInt, kFmtSemis, kFmtPan, kFmtFloat, kFmtBars, kFmtDb, kFmtSec, kFmtSt, kFmtCents, kFmtDiv };

struct ParamSpec {
    MapType map;
    float skew;
    FmtType fmt;
};

static ParamSpec specFor(uint32_t i)
{
    switch (i)
    {
    case LVC_FADE:     return { kMapPow, 3.f, kFmtMs };
    case LVC_MINAMP: case LVC_MAXAMP: return { kMapLin, 1.f, kFmtPct };
    case LVC_MINPAN: case LVC_MAXPAN: return { kMapLin, 1.f, kFmtPan };
    case LVC_MINPITCH: case LVC_MAXPITCH: return { kMapLin, 1.f, kFmtSemis };
    case LVC_DUTY: case LVC_FILLDUTY: return { kMapLin, 1.f, kFmtPct };
    case LVC_MAXPHRS: case LVC_MINPHRS: return { kMapInt, 1.f, kFmtBars };
    case LVC_MAXREP: case LVC_MINREP: return { kMapInt, 1.f, kFmtInt };
    case LVC_SPEED:    return { kMapLin, 1.f, kFmtFloat };
    case LVC_MINBITS: case LVC_MAXBITS: return { kMapLin, 1.f, kFmtBits };
    case LVC_MINFREQ: case LVC_MAXFREQ: return { kMapLog, 1.f, kFmtHz };
    case LVC_MINDELAY: case LVC_MAXDELAY: return { kMapPow, 2.f, kFmtMs };
    case LVC_SEED:     return { kMapInt, 1.f, kFmtInt };
    case LVC_LIMCEIL:  return { kMapLin, 1.f, kFmtDb };
    case LVC_LIMREL:   return { kMapLog, 1.f, kFmtMs };
    case LVC_RVDECAYMIN: case LVC_RVDECAYMAX: return { kMapLog, 1.f, kFmtSec };
    case LVC_LPFREQ: case LVC_HPFREQ: case LVC_LPMIN: case LVC_HPMAX:
    case LVC_MASTERLPFREQ: case LVC_MASTERHPFREQ: case LVC_CRUSHLP: return { kMapLog, 1.f, kFmtHz };
    case LVC_CHPITCH:  return { kMapInt, 1.f, kFmtSt };
    case LVC_CHTUNE:   return { kMapLin, 1.f, kFmtCents };
    case LVC_CHGAIN: case LVC_CHGATETHR: case LVC_MAKEUP:
    case LVC_MBLOW: case LVC_MBMID: case LVC_MBHIGH: case LVC_MBIN: case LVC_MBOUT: return { kMapLin, 1.f, kFmtDb };
    case LVC_CHLOW: case LVC_CHHIGH: return { kMapLog, 1.f, kFmtHz };
    case LVC_CHPOS: case LVC_CHKEY: case LVC_CHSCALE: case LVC_TRPOS: return { kMapInt, 1.f, kFmtInt };
    case LVC_DLYTIMEL: case LVC_DLYTIMER: return { kMapInt, 1.f, kFmtDiv };
    case LVC_DLYMSL: case LVC_DLYMSR: return { kMapLog, 1.f, kFmtMs };
    case LVC_DLYMODE: case LVC_DLYSYNC: case LVC_DLYSTEREO: case LVC_DLYTUNE:
    case LVC_DLYROUTE: case LVC_MIXPOS: case LVC_LIMMODE: case LVC_DYNMODE: return { kMapInt, 1.f, kFmtInt };
    case LVC_CMPTHR:   return { kMapLin, 1.f, kFmtDb };
    case LVC_CMPRATIO: return { kMapLog, 1.f, kFmtFloat };
    case LVC_CMPATT: case LVC_CMPREL: return { kMapLog, 1.f, kFmtMs };
    default:           return { kMapLin, 1.f, kFmtPct };
    }
}

static float toNorm(uint32_t i, float v)
{
    const float mn = controlLimits[i].first, mx = controlLimits[i].second;
    const ParamSpec sp = specFor(i);
    float n;
    switch (sp.map)
    {
    case kMapLog: n = std::log(std::max(v, mn) / mn) / std::log(mx / mn); break;
    case kMapPow: n = std::pow(std::max(0.f, (v - mn) / (mx - mn)), 1.f / sp.skew); break;
    default:      n = (v - mn) / (mx - mn); break;
    }
    return std::max(0.f, std::min(1.f, n));
}

static float fromNorm(uint32_t i, float n)
{
    n = std::max(0.f, std::min(1.f, n));
    const float mn = controlLimits[i].first, mx = controlLimits[i].second;
    const ParamSpec sp = specFor(i);
    switch (sp.map)
    {
    case kMapLog: return mn * std::pow(mx / mn, n);
    case kMapPow: return mn + (mx - mn) * std::pow(n, sp.skew);
    case kMapInt: return std::round(mn + (mx - mn) * n);
    default:      return mn + (mx - mn) * n;
    }
}

static void formatValue(uint32_t i, float v, char* buf, size_t sz)
{
    switch (specFor(i).fmt)
    {
    case kFmtPct:   std::snprintf(buf, sz, "%.0f%%", v * 100.f); break;
    case kFmtMs:    std::snprintf(buf, sz, v < 10.f ? "%.2f ms" : "%.1f ms", v); break;
    case kFmtHz:    if (v < 1000.f) std::snprintf(buf, sz, "%.0f Hz", v); else std::snprintf(buf, sz, "%.2f kHz", v / 1000.f); break;
    case kFmtBits:  std::snprintf(buf, sz, "%.1f bit", v); break;
    case kFmtInt:   std::snprintf(buf, sz, "%d", static_cast<int>(std::round(v))); break;
    case kFmtBars:  std::snprintf(buf, sz, "%d", static_cast<int>(std::round(v))); break;
    case kFmtSemis: std::snprintf(buf, sz, "%+.1f st", v / 100.f); break;
    case kFmtFloat: std::snprintf(buf, sz, "%.3f", v); break;
    case kFmtDb:    std::snprintf(buf, sz, "%.1f dB", v); break;
    case kFmtSec:   std::snprintf(buf, sz, v < 10.f ? "%.1fs" : "%.0fs", v); break;
    case kFmtSt:    std::snprintf(buf, sz, "%+d st", static_cast<int>(std::round(v))); break;
    case kFmtCents: std::snprintf(buf, sz, "%+.0f ct", v); break;
    case kFmtDiv:   std::snprintf(buf, sz, "%s", delayDiv(v).name); break;
    case kFmtPan:
        if (std::fabs(v) < 0.005f) std::snprintf(buf, sz, "C");
        else std::snprintf(buf, sz, "%s%.0f", v < 0.f ? "L" : "R", std::fabs(v) * 100.f);
        break;
    }
}

// Short spelling for the numeric readouts under a range knob: the panel is narrow, so
// "20 Hz – 20.00 kHz" becomes "20–20k" while the tooltip keeps the full precision.
static void formatCompact(uint32_t i, float v, char* buf, size_t sz)
{
    switch (specFor(i).fmt)
    {
    case kFmtPct:   std::snprintf(buf, sz, "%.0f%%", v * 100.f); break;
    case kFmtMs:    std::snprintf(buf, sz, v < 10.f ? "%.1f" : "%.0f", v); break;
    case kFmtHz:
        if (v >= 1000.f) std::snprintf(buf, sz, "%.1fk", v / 1000.f);
        else std::snprintf(buf, sz, "%.0f", v);
        break;
    case kFmtBits:  std::snprintf(buf, sz, "%.0f", v); break;
    case kFmtInt: case kFmtBars: std::snprintf(buf, sz, "%d", static_cast<int>(std::round(v))); break;
    case kFmtSemis: std::snprintf(buf, sz, "%+.1f", v / 100.f); break;
    case kFmtFloat: std::snprintf(buf, sz, "%.2f", v); break;
    case kFmtDb:    std::snprintf(buf, sz, "%.0f", v); break;
    case kFmtSec:   std::snprintf(buf, sz, "%.1f", v); break;
    case kFmtSt:    std::snprintf(buf, sz, "%+d", static_cast<int>(std::round(v))); break;
    case kFmtCents: std::snprintf(buf, sz, "%+.0f", v); break;
    case kFmtPan:
        if (std::fabs(v) < 0.005f) std::snprintf(buf, sz, "C");
        else std::snprintf(buf, sz, "%s%.0f", v < 0.f ? "L" : "R", std::fabs(v) * 100.f);
        break;
    case kFmtDiv:   std::snprintf(buf, sz, "%s", delayDiv(v).name); break;
    }
}

// --------------------------------------------------------------------------------------------------------------------

static constexpr int kNumAlgos = kAlgoCount;
static const char* const kAlgoNames[kNumAlgos] = { "CUTPROC 11", "WARPCUT", "SQPUSHER", "EUCLID", "RATCHET", "GATE" };
static const char* const kAlgoDescriptions[kNumAlgos] = {
    "Classic jungle cutter. Blocks of repeated cuts with stutter fills toward the end of each phrase.",
    "Accelerating / decelerating cut rolls. Blocks are cut straight, or warped into speeding rolls.",
    "Squarepusher-style pre-baked cut sequences, with fills chosen by activity.",
    "Retriggers each half / whole bar on a euclidean rhythm (3-3-2 and friends). Busier in the last bar.",
    "Build-up rolls: retriggers per beat grow across the phrase. Pitch range = riser, pan range = ping-pong.",
    "Trance gate: the audio stays in place, steps are only muted. Random patterns, or click the steps to draw your own.",
};
// identity color per algorithm (independent of the theme), dark / light mode variants
static const uint32_t kAlgoColorsDark[kNumAlgos]  = { 0xFFA94D, 0x38D9F5, 0xF472B6, 0x5EE38A, 0xA78BFA, 0xFACC15 };
static const uint32_t kAlgoColorsLight[kNumAlgos] = { 0xE07800, 0x0891B2, 0xDB2777, 0x16A34A, 0x7C3AED, 0xB45309 };

// --------------------------------------------------------------------------------------------------------------------
// Per-user UI preferences (theme, mode, window size).
// Kept out of the plugin state on purpose: plugin state would change how VST2 hosts save projects and
// break sessions made with LiveCut v1. These are look-and-feel settings, so one file per user is enough.

struct UIPrefs {
    int theme = 0;
    bool dark = true;
    uint width = 0, height = 0;
    std::string author; // last author typed when saving a preset
    bool crt = true;    // CRT look on the visualisers
    std::vector<std::string> favourites; // preset keys ("factory:Name" / "user:Name")
    std::vector<std::string> hidden;     // factory presets the user deleted (keys)
    int lang = -1;      // UiLang; -1 = not chosen yet (follows the system language)
};

// first start: Spanish when the system language is Spanish
static int systemLanguage()
{
    for (const char* var : { "LC_ALL", "LC_MESSAGES", "LANG", "LANGUAGE" })
        if (const char* v = std::getenv(var))
            if (v[0] != '\0')
                return (std::strncmp(v, "es", 2) == 0) ? kLangEs : kLangEn;
    return kLangEn;
}

static std::string prefsDir()
{
   #if defined(_WIN32)
    const char* base = std::getenv("APPDATA");
    return base != nullptr ? std::string(base) + "\\HyperCut" : std::string();
   #elif defined(__APPLE__)
    const char* home = std::getenv("HOME");
    return home != nullptr ? std::string(home) + "/Library/Preferences/HyperCut" : std::string();
   #else
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"))
        if (xdg[0] != '\0')
            return std::string(xdg) + "/HyperCut";
    const char* home = std::getenv("HOME");
    return home != nullptr ? std::string(home) + "/.config/HyperCut" : std::string();
   #endif
}

static std::string prefsFile()
{
    const std::string dir = prefsDir();
   #if defined(_WIN32)
    return dir.empty() ? dir : dir + "\\ui.conf";
   #else
    return dir.empty() ? dir : dir + "/ui.conf";
   #endif
}

static UIPrefs loadPrefs()
{
    UIPrefs p;
    const std::string path = prefsFile();
    if (path.empty())
        return p;
    bool sawCrt = false;
    if (FILE* f = std::fopen(path.c_str(), "r"))
    {
        char line[192];
        while (std::fgets(line, sizeof(line), f) != nullptr)
        {
            if (std::strncmp(line, "author=", 7) == 0 || std::strncmp(line, "fav=", 4) == 0 || std::strncmp(line, "hide=", 5) == 0)
            {
                const char* eq = std::strchr(line, '=');
                std::string v(eq + 1);
                while (! v.empty() && (v.back() == '\n' || v.back() == '\r')) v.pop_back();
                if (line[0] == 'a') p.author = v;
                else if (line[0] == 'f') p.favourites.push_back(v);
                else p.hidden.push_back(v);
                continue;
            }
            int iv = 0;
            uint w = 0, h = 0;
            char sv[16] = {};
            if (std::sscanf(line, "theme=%d", &iv) == 1)
                p.theme = std::max(0, std::min(kNumThemes - 1, iv));
            else if (std::sscanf(line, "mode=%15s", sv) == 1)
                p.dark = std::strcmp(sv, "light") != 0;
            else if (std::sscanf(line, "crt=%d", &iv) == 1)
            {
                p.crt = iv != 0;
                sawCrt = true;
            }
            else if (std::sscanf(line, "lang=%15s", sv) == 1)
                p.lang = std::strcmp(sv, "es") == 0 ? kLangEs : kLangEn;
            else if (std::sscanf(line, "size=%ux%u", &w, &h) == 2)
            {
                p.width = w;
                p.height = h;
            }
        }
        std::fclose(f);
    }
    // Light mode starts with the CRT look off unless the user has chosen it explicitly.
    if (! sawCrt)
        p.crt = p.dark;
    return p;
}

static void savePrefs(const UIPrefs& p)
{
    const std::string dir = prefsDir();
    if (dir.empty())
        return;
   #if defined(_WIN32)
    _mkdir(dir.c_str());
   #else
    mkdir(dir.c_str(), 0755);
   #endif
    if (FILE* f = std::fopen(prefsFile().c_str(), "w"))
    {
        std::fprintf(f, "theme=%d\nmode=%s\ncrt=%d\n", p.theme, p.dark ? "dark" : "light", p.crt ? 1 : 0);
        if (p.lang >= 0)
            std::fprintf(f, "lang=%s\n", p.lang == kLangEs ? "es" : "en");
        if (p.width > 0 && p.height > 0)
            std::fprintf(f, "size=%ux%u\n", p.width, p.height);
        if (! p.author.empty())
            std::fprintf(f, "author=%s\n", p.author.c_str());
        for (const std::string& k : p.favourites)
            std::fprintf(f, "fav=%s\n", k.c_str());
        for (const std::string& k : p.hidden)
            std::fprintf(f, "hide=%s\n", k.c_str());
        std::fclose(f);
    }
}

// --------------------------------------------------------------------------------------------------------------------

// --------------------------------------------------------------------------------------------------------------------
// Presets
//
// A preset is a complete set of parameter values. Factory presets are listed here as overrides of the defaults.
// User presets are plain text files ("symbol=value" per line, plus name= and author=) in
// <prefs dir>/presets/*.lcpreset, so they are
// readable, diffable and survive new parameters being added (missing values fall back to the default).
// Algorithm values: 0 CutProc11, 0.5 Euclid, 1 WarpCut, 1.5 Ratchet, 2 SQPusher (see algoFromParam); gate=1 selects
// the trance gate instead (gatepat1 / gatepat2: step bit masks, bit 0 = step 1).

struct FactoryPreset {
    const char* name;
    const char* category;
    const char* data;   // "symbol=value;symbol=value" (symbol without the "livecut_" prefix)
    const char* author; // nullptr = "HyperCut"
};

static const FactoryPreset kFactoryPresets[] = {
    { "Init", "Basic", "" },
    // ---- by Hexamorphical ----
    { "Jungle Classic", "Jungle",
      "fade=0;minpan=-0.00052267313;maxpan=-0.00052267313;minpitch=-2400;maxpitch=2400;crusher=1"
      ";minbits=20.0380764;minfreq=2475.34351;mindelay=1;maxdelay=4.45629597;limiter=1"
      ";limceil=-0.856194496;mincut=1;transient=1;trsustain=-0.487063766",
      "Hexamorphical" },
    { "Instant Colorbass", "FX",
      "cutproc=0.5;fade=0;minpan=-0.00286000967;maxpan=-0.00286000967;activity=1;minbits=14.3492155"
      ";minfreq=4772.875;reso=1;euslice=4;filter=0;lpmin=20;rvchance=1;rvsendmin=0"
      ";rvdecaymin=0.200000003;masterhpfreq=30.2712231;rvmode=1;fxorder=12;chroma=1;chpos=0;chkey=3"
      ";chcolor=1.56420016;chgain=10.9368019;chlow=251.031387;chhigh=20000;chmorph=1"
      ";chmorphamt=0.832600117;chgatethr=-83.2320099",
      "Hexamorphical" },
    { "Kickbass-Fills", "Rolls",
      "cutproc=1;reso=0.50795877;limiter=1;limceil=0;mincut=1;fillmode=1;fillcycle=0;fillbars=0"
      ";hpmax=2659.40625;transient=1",
      "Hexamorphical" },
    { "Little Bits", "FX",
      "minpan=0.0424896479;maxpan=0.0424896479;duty=0.57569927;crusher=1;minbits=11.6534796"
      ";minfreq=852.505005;feedback=0.899999976;mindelay=1;maxdelay=7.07895756;reso=0.968221068"
      ";limceil=0;lpmin=336.128571;reverb=1;rvsendmin=0.701431453;rvsendmax=1;rvdecaymin=0.72362709"
      ";rvdecaymax=2.54552794;rvmode=1;fxorder=14;chroma=1;chscale=1;chcolor=1.57285166;chlow=20"
      ";chhigh=20000;chmorphamt=1;chgatethr=-38.2487411;transient=1;trsustain=-1",
      "Hexamorphical" },
    { "Lowpass Rainbow", "FX",
      "crusher=1;minbits=11.6534796;minfreq=852.505005;feedback=0.899999976;mindelay=1"
      ";maxdelay=7.07895756;reso=0.968221068;lpmin=336.128571;fxorder=14;chroma=1;chpos=0;chscale=1"
      ";chlow=20;chhigh=20000;route=-1;transient=1;trpos=1",
      "Hexamorphical" },
    { "Lush Pad Gater", "Gate",
      "cutproc=1;fade=12.0214281;minpan=0.0499122143;maxpan=0.0499122143;minpitch=119.789307"
      ";maxpitch=119.789307;duty=0.94685781;maxphrs=5;maxrep=2;minrep=1;stutter=0.820256889"
      ";area=0.502915382;straight=0.22785604;regular=0.696587205;ritard=0.603043318;speed=0.90705812"
      ";activity=0.401636899;crusher=1;minfreq=2980.49561;comb=1;type=1;feedback=0.275582701;seed=11"
      ";reso=1;mincut=1;eudensity=0.368411243;euchance=0.718687773;raintensity=0.811035573"
      ";racurve=0.280992955;euslice=4;lpmin=476.33844;reverb=1;rvchance=0.303105265;rvsendmin=0"
      ";rvsendmax=1;rvdecaymin=0.200000003;rvdecaymax=0.711017489;rvdamp=0;chroma=1;chlow=20"
      ";chhigh=20000;route=333;makeup=-5.68665934;gate=1;gatemode=1;gatedensity=0.25310123;gatevary=0"
      ";gatepat1=16351;gatepat2=16191;gateenv1=61680;gateenv2=61680;gateenv3=3840;gateenv4=61455"
      ";gateenv5=240;gateenv6=61440;gateenv7=3;gatetension1=60596;gatetension2=33151;gatetension3=64641"
      ";gatetie1=71;gatelp=1;dlymode=1;dlytimel=8;dlymsl=55.0101814;dlymix=0.216811731;dlytone=0",
      "Hexamorphical" },
    { "Skrill Vocals", "Glitch",
      "subdiv=3;fade=0;minpan=-0.0209413767;maxpan=-0.0209413767;duty=0.495138437;fillduty=0.507528186"
      ";maxrep=0;crusher=1;minbits=21.8020306;minfreq=4638.41699;seed=16;reso=1;limiter=1;limceil=-12"
      ";limrel=10;mincut=1;raintensity=0.699999988;filter=0;lpmin=713.919739;rvsize=0.800000012"
      ";masterhpfreq=57.0603104;rvmode=1;chroma=1;chkey=9;chscale=10;chcolor=1.06726384;chpitch=12"
      ";chlow=20;chhigh=20000;trpos=3;makeup=9.70075035;dlymode=1;dlytimel=8;dlymix=0.24159424"
      ";dlytone=1",
      "Hexamorphical" },
    { "Weird SFX", "FX",
      "minpan=0.0424896479;maxpan=0.0424896479;duty=0.57569927;minbits=21.2756653;minfreq=4798.16504"
      ";comb=1;type=1;feedback=0.899999976;mindelay=1;maxdelay=26.6393318;reso=0.968221068;limiter=1"
      ";limceil=-12;limrel=10;lpmin=336.128571;reverb=1;rvsendmin=0.701431453;rvsendmax=1"
      ";rvdecaymin=0.72362709;rvdecaymax=2.54552794;rvmode=1;fxorder=14;chscale=1;chcolor=1.57285166"
      ";chlow=20;chhigh=20000;chmorphamt=1;chgatethr=-38.2487411;route=535;transient=1;trsustain=-1"
      ";makeup=11.5688629",
      "Hexamorphical" },
};
static constexpr int kNumFactoryPresets = sizeof(kFactoryPresets) / sizeof(kFactoryPresets[0]);

static int symbolIndex(const char* sym)
{
    for (int i = 0; i < LVC_CONTROL_NR; ++i)
        if (std::strcmp(LVC_SYMBOLS[i], sym) == 0)
            return i;
    return -1;
}

static void factoryValues(const FactoryPreset& fp, float* out)
{
    for (int i = 0; i < LVC_CONTROL_NR; ++i)
        out[i] = LVC_DEFAULTS[i];
    std::string data(fp.data);
    size_t pos = 0;
    while (pos < data.size())
    {
        const size_t end = std::min(data.find(';', pos), data.size());
        const std::string item = data.substr(pos, end - pos);
        const size_t eq = item.find('=');
        if (eq != std::string::npos)
        {
            const int idx = symbolIndex(("livecut_" + item.substr(0, eq)).c_str());
            if (idx >= 0)
                out[idx] = limit<float>(static_cast<float>(std::atof(item.substr(eq + 1).c_str())),
                                        controlLimits[idx].first, controlLimits[idx].second);
        }
        pos = end + 1;
    }
}

static std::string presetsDir()
{
    const std::string dir = prefsDir();
   #if defined(_WIN32)
    return dir.empty() ? dir : dir + "\\presets";
   #else
    return dir.empty() ? dir : dir + "/presets";
   #endif
}

static std::string presetPath(const std::string& name)
{
    std::string safe;
    for (char c : name)
        safe += (std::isalnum(static_cast<unsigned char>(c)) || c == ' ' || c == '-' || c == '_' || c == '.') ? c : '_';
   #if defined(_WIN32)
    return presetsDir() + "\\" + safe + ".lcpreset";
   #else
    return presetsDir() + "/" + safe + ".lcpreset";
   #endif
}

static bool readPresetFile(const std::string& path, std::string& name, std::string& author, std::string& category, float* out)
{
    FILE* f = std::fopen(path.c_str(), "r");
    if (f == nullptr)
        return false;
    bool seen[LVC_CONTROL_NR] = {};
    for (int i = 0; i < LVC_CONTROL_NR; ++i)
        out[i] = LVC_DEFAULTS[i];
    char line[256];
    while (std::fgets(line, sizeof(line), f) != nullptr)
    {
        std::string l(line);
        while (! l.empty() && (l.back() == '\n' || l.back() == '\r'))
            l.pop_back();
        if (l.empty() || l[0] == '#')
            continue;
        const size_t eq = l.find('=');
        if (eq == std::string::npos)
            continue;
        const std::string key = l.substr(0, eq), val = l.substr(eq + 1);
        if (key == "name")
        {
            name = val;
            continue;
        }
        if (key == "author")
        {
            author = val;
            continue;
        }
        if (key == "category")
        {
            category = val;
            continue;
        }
        const int idx = symbolIndex(key.c_str());
        if (idx >= 0)
        {
            out[idx] = limit<float>(static_cast<float>(std::atof(val.c_str())), controlLimits[idx].first, controlLimits[idx].second);
            seen[idx] = true;
        }
    }
    std::fclose(f);
    if (seen[LVC_LPFREQ] && ! seen[LVC_LPMIN]) out[LVC_LPMIN] = out[LVC_LPFREQ];
    if (seen[LVC_HPFREQ] && ! seen[LVC_HPMAX]) out[LVC_HPMAX] = out[LVC_HPFREQ];
    // Old presets have a single feedback / mix value - keep the old sound by using it as both bounds.
    if (seen[LVC_FEEDBACK] && ! seen[LVC_MINFEEDBACK]) out[LVC_MINFEEDBACK] = out[LVC_FEEDBACK];
    if (seen[LVC_DLYMIX] && ! seen[LVC_MINDLYMIX]) out[LVC_MINDLYMIX] = out[LVC_DLYMIX];
    return true;
}

static bool writePresetFile(const std::string& name, const std::string& author, const std::string& category,
                            const float* values)
{
    const std::string pdir = prefsDir(), dir = presetsDir();
    if (dir.empty())
        return false;
   #if defined(_WIN32)
    _mkdir(pdir.c_str());
    _mkdir(dir.c_str());
   #else
    mkdir(pdir.c_str(), 0755);
    mkdir(dir.c_str(), 0755);
   #endif
    FILE* f = std::fopen(presetPath(name).c_str(), "w");
    if (f == nullptr)
        return false;
    std::fprintf(f, "# HyperCut preset\nname=%s\n", name.c_str());
    if (! author.empty())
        std::fprintf(f, "author=%s\n", author.c_str());
    if (! category.empty())
        std::fprintf(f, "category=%s\n", category.c_str());
    for (int i = 0; i < LVC_CONTROL_NR; ++i)
        std::fprintf(f, "%s=%.9g\n", LVC_SYMBOLS[i], static_cast<double>(values[i]));
    std::fclose(f);
    return true;
}

static std::vector<std::string> listPresetFiles()
{
    std::vector<std::string> files;
    const std::string dir = presetsDir();
    if (DIR* d = opendir(dir.c_str()))
    {
        while (dirent* e = readdir(d))
        {
            const std::string n(e->d_name);
            if (n.size() > 9 && n.compare(n.size() - 9, 9, ".lcpreset") == 0)
               #if defined(_WIN32)
                files.push_back(dir + "\\" + n);
               #else
                files.push_back(dir + "/" + n);
               #endif
        }
        closedir(d);
    }
    return files;
}

// --------------------------------------------------------------------------------------------------------------------

struct ViewZoom {
    float time = 1.f;    // horizontal zoom factor
    float amp = 1.f;     // vertical (amplitude) zoom factor
    float offset = 0.f;  // left edge of the view, 0..1 of the content (pannable views only)
};

// --------------------------------------------------------------------------------------------------------------------

class HyperCutUI : public UI
{
    // parameter mirror
    float pv[LVC_CONTROL_NR];

    // visualisation
    LiveCutVis::State* vis = nullptr;
    LiveCutVis::Phrase phrase {};
    LiveCutVis::Phrase prevPhrase {};

    // theme
    int themeIndex = 0;
    bool darkMode = true;
    Palette P;

    // fonts
    ImGuiContext* context = nullptr;
    ImFont* fBody = nullptr;
    ImFont* fSmall = nullptr;
    ImFont* fBold = nullptr;
    ImFont* fLogo = nullptr;
    float fontBuiltScale = 1.f;
    float fontAdj = 1.f;
    bool fontRebuildPending = false;
    float fontWantedScale = 1.f;

    // layout scale
    float s = 1.f;
    double hostScale = 1.0;

    // interaction state
    float dragNorm = 0.f;
    int rangeHandle = 0; // active handle of a min/max range knob: 0 = min, 1 = max
    bool resizing = false;
    ImVec2 resizeStartMouse, resizeStartSize;
    bool cursorIsResize = false;
    float algoAnim = -1.f;
    int gatePaintValue = -1; // trance gate drawing: 1 = opening steps, 0 = muting, -1 = not drawing
    int gateDragMode = 0;    // trance gate sequencer: 0 none, 1 painting steps, 2 right-drag envelope
    int gateDragStep = -1, gateDragStart = 0, gatePaintLast = -1;
    float gateDragStartF = 0.f;
    float gateDragY = 0.f, gateWheelAcc = 0.f;
    int framesSinceOpen = 0;
    bool sizeDirty = false;

    // visualiser zoom + envelope lanes (per window, not saved)
    ViewZoom zBuf, zScope;

    float transMeter = 0.f; // transient shaper gain meter, held for display

    // Smoothed UI copies of the per-slice effect values written to the scope by the DSP.
    // These drive the little insets in the filter and crush panels (like the docs' visualisations).
    float fxViewBits = 32.f, fxViewRate = 44100.f, fxViewLP = 20000.f, fxViewHP = 20.f;

    // Smoothed current values that rotate the pointers of the min/max range knobs.

    // Sliding selection indicator for segmented controls. The second half is for alternate views
    // of the same parameter (the gate's RATE selector and the main SUBDIVISION selector).
    float segSelPos[LVC_CONTROL_NR * 2] {};
    bool  segSelInit[LVC_CONTROL_NR * 2] {};

    // The DSP publishes the per-slice value for each range pair; return it for the UI marker.
    // -1 means "not available" (no audio running yet).
    float currentParamValue(uint32_t idx)
    {
        if (vis == nullptr || idx >= LiveCutVis::kMaxParams || ! vis->paramCurrentValid[idx])
            return -1.f;
        // exact: the pointer shows the value the DSP is using right now, no easing
        return vis->paramCurrent[idx];
    }

    // CRT look of the visualisers: each screen is copied to a texture in the middle of ImGui's rendering and drawn
    // back curved, with phosphor ghosting, bloom, scanlines and grain (plain OpenGL 1.1 calls, no shaders)
    struct CrtScreen { GLuint tex = 0; int w = 0, h = 0; bool history = false; };
    static constexpr int kCrtMax = 4;
    CrtScreen crtScreens[kCrtMax];
    ImRect crtRects[kCrtMax];
    float crtRound[kCrtMax] {};
    int crtCount = 0;
    GLuint crtNoise = 0;
    bool crtEnabled = true;
    uint32_t crtSeed = 0x9E3779B9u;

    // Procedural frost textures used by the freeze overlay. One holds a cloudy ice-density map,
    // the other a sharper vein map; they are composited with multiply + screen + additive passes.
    GLuint frostBaseTex = 0;
    ImRect frostRects[3];      // freeze frost: the visualiser panels (set by the layout each frame)
    int frostCount = 0;
    float frostRadius = 0.f;
    GLuint frostVeinTex = 0;

    // Spectral Pitchmap: moved level per pitch class, smoothed for the keyboard glow
    float chGlow[12] {};
    // spectrum view: per-note levels smoothed for display, region edge being dragged (0 = low, 1 = high)
    float chDispDry[LiveCutVis::kChromaNotes] {}, chDispTuned[LiveCutVis::kChromaNotes] {};
    int chRegionDrag = -1;

    // signal-flow ribbon: drag + animation state of the movable row (slicer, four effects, Chroma)
    static constexpr int kFlowRow = kFlowItems;
    int flowDrag = -1;
    int flowPreview[kFlowRow] = { kRouteSlice, kFxTransient, 0, 1, 2, 3, 4 };
    float flowX[kFlowRow] = {};
    bool flowReady = false;
    ImVec2 flowPressPos;
    bool flowMoved = false;
    bool showEnv[6] = { true, true, true, true, true, true }; // amp, bits, rate, comb, lowpass, reverb send: all shown by default
    ImVec2 envPts[6][2048];

    // antialiased output view scratch buffers
    static constexpr int kScopePts = 2048;
    float sX[kScopePts], sTop[kScopePts], sBot[kScopePts], sGTop[kScopePts], sGBot[kScopePts], sEnvY[kScopePts], sEnvB[kScopePts];
    ImU32 sFill[kScopePts], sLine[kScopePts], sGCol[kScopePts], sEnvC[kScopePts];
    uint8_t sFlags[kScopePts];
    int16_t sBlk[kScopePts];
    bool sBypass[kScopePts];
    ImVec2 contourPts[kScopePts];

    // undo / redo
    struct UndoChange { uint32_t idx; float before, after; };
    struct UndoEntry { std::vector<UndoChange> changes; double time; bool wheel; };
    float committed[LVC_CONTROL_NR];
    bool touched[LVC_CONTROL_NR] = {};
    bool wheelEdit = false;
    std::vector<UndoEntry> undoStack, redoStack;

    // presets
    struct PresetEntry {
        std::string name;
        std::string author;
        std::string category;
        std::string path; // empty for factory presets
        float values[LVC_CONTROL_NR];
    };
    std::vector<PresetEntry> presets;
    int currentPreset = 0;
    std::string currentName = "Init";
    float presetRef[LVC_CONTROL_NR];
    char saveName[64] = {};
    char saveAuthor[64] = {};
    char saveCategory[48] = {};
    char presetSearch[64] = {};
    bool presetBrowserOpening = false; // ignore the click that opens the overlay, or it lands on a row below it
    std::vector<std::string> favourites, hiddenFactory; // preset keys, remembered per user
    bool favOnly = false;      // list only favourites
    int deleteArmed = -1;      // preset whose delete button was clicked once (a second click deletes)
    int presetSortCol = -1;   // -1 = default order (factory first), 0 name, 1 author, 2 category
    bool presetSortDesc = false;
    std::string authorName; // remembered between saves (per user)
    static constexpr const char* kFactoryAuthor = "HyperCut";

    // the v0.1 sidebar artwork is now a fixed popup overlay; this is its design width
    static constexpr float kSideW = 440.f;
    bool saveFocus = false;

    std::mt19937 rng { std::random_device{}() };
    uint lastSavedW = 0, lastSavedH = 0;
    bool mbShowOutput = false; // multiband mode: the master LCD shows the output meter instead of the bands
    float mbLevelDisp[3] = { -120.f, -120.f, -120.f }, mbGainDisp[3] = { 0.f, 0.f, 0.f }; // multiband display
    // master peak meter state (L, R)
    float meterPeakDb[2] = { -100.f, -100.f }, meterHoldDb[2] = { -100.f, -100.f };
    double meterHoldT[2] = { 0.0, 0.0 };
    bool meterOver[2] = { false, false };

public:
    HyperCutUI()
        : UI(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT, false)
    {
        hostScale = getScaleFactor();

        const uint minW = static_cast<uint>(kMinW * hostScale);
        const uint minH = static_cast<uint>(kMinH * hostScale);
        setGeometryConstraints(minW, minH, false, false);

        if (! d_isEqual(hostScale, 1.0))
            setSize(static_cast<uint>(DISTRHO_UI_DEFAULT_WIDTH * hostScale),
                    static_cast<uint>(DISTRHO_UI_DEFAULT_HEIGHT * hostScale));

        for (int32_t i = 0; i < LVC_CONTROL_NR; i++)
            pv[i] = LVC_DEFAULTS[i];

        vis = getLiveCutVisState(getPluginInstancePointer());

        std::memcpy(committed, pv, sizeof(committed));
        std::memcpy(presetRef, pv, sizeof(presetRef));
        rescanPresets();

        // user preferences: theme, mode and last window size
        {
            const UIPrefs prefs = loadPrefs();
            themeIndex = prefs.theme;
            darkMode = prefs.dark;
            authorName = prefs.author;
            crtEnabled = prefs.crt;
            uiLang() = prefs.lang >= 0 ? prefs.lang : systemLanguage();
            favourites = prefs.favourites;
            hiddenFactory = prefs.hidden;
            rescanPresets();
            lastSavedW = prefs.width;
            lastSavedH = prefs.height;
            uint savedW = prefs.width, savedH = prefs.height;
            // sizes saved by other layouts (1740 x 760 before the master rack, 1740 x 976 by a test build with a
            // second rack unit): keep the width and fit the height, so the modules come back at the same scale
            const float aspect = savedH > 0 ? static_cast<float>(savedW) / static_cast<float>(savedH) : 0.f;
            if (savedW > 0 && savedH > 0 && (aspect > 2.15f || (aspect > 1.74f && aspect < 1.82f)))
                savedH = static_cast<uint>(static_cast<float>(savedW) * kBaseH / kBaseW + 0.5f);
            if (savedW >= kMinW * hostScale && savedH >= kMinH * hostScale
                && savedW < 8192 && savedH < 8192)
                setSize(savedW, savedH);
        }

        context = ImGui::GetCurrentContext();

        ImGuiIO& io = ImGui::GetIO();
        io.ConfigWindowsMoveFromTitleBarOnly = true;

        P.build(themeIndex, darkMode);
        s = computeScale();
        buildFonts(s);
        applyImGuiStyle();
    }

protected:
    // ----------------------------------------------------------------------------------------------------------------
    // DSP/Plugin callbacks

    ~HyperCutUI() override
    {
        for (int i = 0; i < kCrtMax; ++i)
            if (crtScreens[i].tex != 0)
                glDeleteTextures(1, &crtScreens[i].tex);
        if (crtNoise != 0)
            glDeleteTextures(1, &crtNoise);
        if (frostBaseTex != 0)
            glDeleteTextures(1, &frostBaseTex);
        if (frostVeinTex != 0)
            glDeleteTextures(1, &frostVeinTex);
    }

    void parameterChanged(uint32_t index, float value) override
    {
        if (index >= LVC_CONTROL_NR)
            return;
        pv[index] = value;
        if (! touched[index])
            committed[index] = value; // host change (automation, preset, session load): not an undo step
        repaint();
    }

    // the single placeholder program changes nothing (it only keeps VST3 parameter IDs compatible with v1)
    void programLoaded(uint32_t) override {}

    // ----------------------------------------------------------------------------------------------------------------
    // Undo / redo
    //
    // Every change made from this UI goes through setParam(), which marks the parameter as touched. Once the mouse
    // is released (or right away for clicks, presets and dice), the touched parameters that really changed become
    // one history entry. Host automation is not recorded: it only moves the "committed" baseline.


    void commitUndo(bool force = false)
    {
        if (! force && (ImGui::IsMouseDown(ImGuiMouseButton_Left) || ImGui::IsMouseDown(ImGuiMouseButton_Right)))
            return;

        std::vector<UndoChange> changes;
        for (uint32_t i = 0; i < LVC_CONTROL_NR; ++i)
        {
            if (! touched[i])
                continue;
            touched[i] = false;
            if (pv[i] != committed[i])
                changes.push_back({ i, committed[i], pv[i] });
            committed[i] = pv[i];
        }
        const bool wheel = wheelEdit;
        wheelEdit = false;
        if (changes.empty())
            return;

        const double now = ImGui::GetTime();
        // consecutive mouse-wheel steps on the same control become one step
        if (wheel && ! undoStack.empty() && undoStack.back().wheel && now - undoStack.back().time < 0.6
            && undoStack.back().changes.size() == changes.size())
        {
            bool same = true;
            for (size_t k = 0; k < changes.size(); ++k)
                same = same && undoStack.back().changes[k].idx == changes[k].idx;
            if (same)
            {
                for (size_t k = 0; k < changes.size(); ++k)
                    undoStack.back().changes[k].after = changes[k].after;
                undoStack.back().time = now;
                redoStack.clear();
                return;
            }
        }

        undoStack.push_back({ changes, now, wheel });
        if (undoStack.size() > 200)
            undoStack.erase(undoStack.begin());
        redoStack.clear();
    }

    void applyHistory(const UndoEntry& e, bool useBefore)
    {
        for (const UndoChange& c : e.changes)
        {
            const float v = useBefore ? c.before : c.after;
            editParameter(c.idx, true);
            pv[c.idx] = v;
            setParameterValue(c.idx, v);
            editParameter(c.idx, false);
            committed[c.idx] = v;
            touched[c.idx] = false;
        }
    }

    void undo()
    {
        commitUndo(true);
        if (undoStack.empty())
            return;
        UndoEntry e = undoStack.back();
        undoStack.pop_back();
        applyHistory(e, true);
        redoStack.push_back(e);
    }

    void redo()
    {
        commitUndo(true);
        if (redoStack.empty())
            return;
        UndoEntry e = redoStack.back();
        redoStack.pop_back();
        applyHistory(e, false);
        undoStack.push_back(e);
    }

    // set many parameters as one gesture + one undo step
    void applyValues(const float* values)
    {
        for (uint32_t i = 0; i < LVC_CONTROL_NR; ++i)
            if (values[i] != pv[i])
                setParamGesture(i, values[i]);
        commitUndo(true);
    }

    // ----------------------------------------------------------------------------------------------------------------
    // Presets


    void rescanPresets()
    {
        presets.clear();
        std::vector<PresetEntry> user;
        for (const std::string& path : listPresetFiles())
        {
            PresetEntry e;
            e.path = path;
            if (readPresetFile(path, e.name, e.author, e.category, e.values))
            {
                if (e.name.empty())
                    e.name = path.substr(path.find_last_of("/\\") + 1);
                user.push_back(e);
            }
        }
        auto userHas = [&](const char* name) {
            for (const PresetEntry& u : user)
                if (u.name == name) return true;
            return false;
        };
        for (int i = 0; i < kNumFactoryPresets; ++i)
        {
            if (isHidden(std::string("factory:") + kFactoryPresets[i].name))
                continue; // deleted by the user (factory presets can only be hidden)
            if (userHas(kFactoryPresets[i].name))
                continue; // the user's own preset of that name takes its place
            PresetEntry e;
            e.name = kFactoryPresets[i].name;
            e.author = kFactoryPresets[i].author != nullptr ? kFactoryPresets[i].author : kFactoryAuthor;
            e.category = kFactoryPresets[i].category;
            factoryValues(kFactoryPresets[i], e.values);
            presets.push_back(e);
        }
        std::sort(user.begin(), user.end(), [](const PresetEntry& x, const PresetEntry& y) {
            std::string a = x.name, b = y.name;
            for (char& c : a) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            for (char& c : b) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return a < b;
        });
        for (const PresetEntry& e : user)
            presets.push_back(e);

        // keep pointing at the same preset by name
        currentPreset = -1;
        for (size_t i = 0; i < presets.size(); ++i)
            if (presets[i].name == currentName)
                currentPreset = static_cast<int>(i);
    }

    void loadPreset(int index)
    {
        if (index < 0 || index >= static_cast<int>(presets.size()))
            return;
        applyValues(presets[index].values);
        currentPreset = index;
        currentName = presets[index].name;
        std::memcpy(presetRef, presets[index].values, sizeof(presetRef));
    }

    void savePreset(const std::string& name)
    {
        if (name.empty())
            return;
        if (writePresetFile(name, saveAuthor, saveCategory, pv))
        {
            authorName = saveAuthor;
            persistPrefs();
            currentName = name;
            std::memcpy(presetRef, pv, sizeof(presetRef));
            rescanPresets();
        }
    }

    // a preset's identity for favourites / hiding (names can repeat between factory and user presets)
    static std::string presetKey(const PresetEntry& pe) { return (pe.path.empty() ? "factory:" : "user:") + pe.name; }
    bool isFavourite(const PresetEntry& pe) const
    {
        return std::find(favourites.begin(), favourites.end(), presetKey(pe)) != favourites.end();
    }
    bool isHidden(const std::string& key) const
    {
        return std::find(hiddenFactory.begin(), hiddenFactory.end(), key) != hiddenFactory.end();
    }
    void toggleFavourite(const PresetEntry& pe)
    {
        const std::string k = presetKey(pe);
        auto it = std::find(favourites.begin(), favourites.end(), k);
        if (it != favourites.end()) favourites.erase(it);
        else favourites.push_back(k);
        persistPrefs();
    }

    // user presets: the file is deleted. Factory presets are built in: they are hidden instead (can be restored).
    void deletePreset(int index)
    {
        if (index < 0 || index >= static_cast<int>(presets.size()))
            return;
        const PresetEntry& pe = presets[static_cast<size_t>(index)];
        if (pe.path.empty())
        {
            hiddenFactory.push_back(presetKey(pe));
            persistPrefs();
        }
        else
        {
            std::remove(pe.path.c_str());
        }
        if (pe.name == currentName)
            currentName += " (deleted)";
        rescanPresets();
    }

    void restoreHiddenPresets()
    {
        hiddenFactory.clear();
        persistPrefs();
        rescanPresets();
    }

    bool presetModified() const
    {
        for (int i = 0; i < LVC_CONTROL_NR; ++i)
            if (std::fabs(pv[i] - presetRef[i]) > 1e-4f * std::max(1.f, std::fabs(presetRef[i])))
                return true;
        return false;
    }

    // ----------------------------------------------------------------------------------------------------------------
    // Randomizers (musically sensible ranges, each applied as one undo step)

    float rnd(float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); }
    float rndLog(float a, float b) { return std::exp(rnd(std::log(a), std::log(b))); }
    bool chance(float p) { return rnd(0.f, 1.f) < p; }
    int pick(const float* weights, int n)
    {
        float total = 0.f;
        for (int i = 0; i < n; ++i) total += weights[i];
        float r = rnd(0.f, total);
        for (int i = 0; i < n; ++i)
        {
            if (r < weights[i]) return i;
            r -= weights[i];
        }
        return n - 1;
    }

    void randSequence(float* v)
    {
        static const float subdivWeights[7] = { 1.f, 4.f, 2.f, 3.f, 0.4f, 1.f, 0.6f }; // 6 8 12 16 18 24 32
        v[LVC_SUBDIV] = static_cast<float>(pick(subdivWeights, 7));
        static const float minCutWeights[3] = { 6.f, 2.5f, 1.5f };
        v[LVC_MINCUT] = static_cast<float>(pick(minCutWeights, 3));
        const float mn = std::round(rnd(1.f, 2.99f));
        v[LVC_MINPHRS] = mn;
        v[LVC_MAXPHRS] = std::min(8.f, mn + std::round(rnd(0.f, 4.f)));
    }

    void randAlgorithmParams(float* v, int algo)
    {
        switch (algo)
        {
        case kAlgoCutProc11:
            v[LVC_STUTTER] = rnd(0.3f, 1.f);
            v[LVC_AREA] = rnd(0.2f, 1.f);
            v[LVC_MINREP] = std::round(rnd(0.f, 1.f));
            v[LVC_MAXREP] = std::round(rnd(v[LVC_MINREP], 3.f));
            break;
        case kAlgoWarpCut:
            v[LVC_STRAIGHT] = rnd(0.1f, 0.8f);
            v[LVC_REGULAR] = rnd(0.2f, 0.9f);
            v[LVC_RITARD] = rnd(0.2f, 0.8f);
            v[LVC_SPEED] = rnd(0.7f, 0.98f);
            break;
        case kAlgoSQPusher:
            v[LVC_ACTIVITY] = rnd(0.2f, 1.f);
            break;
        case kAlgoEuclid:
            v[LVC_EUDENSITY] = rnd(0.15f, 0.8f);
            v[LVC_EUCHANCE] = rnd(0.5f, 1.f);
            v[LVC_EUSLICE] = std::round(rnd(0.f, 4.f));
            break;
        case kAlgoGate:
            if (v[LVC_GATEMODE] > 0.5f)
            {
                // pattern mode: a new drawn pattern, denser on the beats
                const int n = std::min(LVC_GATE_MAX_STEPS, static_cast<int>(LVC_SUBDIV_OPTIONS[limit<int>(static_cast<int>(v[LVC_SUBDIV] + 0.5f), 0, 6)]));
                const float density = rnd(0.35f, 0.8f);
                uint32_t m = 0;
                for (int st = 0; st < n; ++st)
                    if (chance((st * 4) % n == 0 ? 0.85f : density))
                        m |= 1u << st;
                if (m == 0)
                    m = 1u;
                // repeat it over the steps the current subdivision does not use, so a change of SubDiv still has steps
                for (int st = n; st < LVC_GATE_MAX_STEPS; ++st)
                    if ((m >> (st % n)) & 1u)
                        m |= 1u << st;
                v[LVC_GATEPAT1] = static_cast<float>(m & 0xFFFFu);
                v[LVC_GATEPAT2] = static_cast<float>((m >> 16) & 0xFFFFu);
            }
            else
            {
                v[LVC_GATEDENSITY] = rnd(0.35f, 0.85f);
                v[LVC_GATEVARY] = rnd(0.f, 0.5f);
            }
            break;
        default:
            v[LVC_RAINTENSITY] = rnd(0.3f, 1.f);
            v[LVC_RACURVE] = rnd(0.f, 1.f);
            break;
        }
    }

    void randShape(float* v)
    {
        if (chance(0.6f)) { v[LVC_MINAMP] = 1.f; v[LVC_MAXAMP] = 1.f; }
        else { v[LVC_MINAMP] = rnd(0.5f, 1.f); v[LVC_MAXAMP] = rnd(v[LVC_MINAMP], 1.f); }
        const float width = chance(0.3f) ? 0.f : rnd(0.1f, 0.8f);
        v[LVC_MINPAN] = -width;
        v[LVC_MAXPAN] = width;
        const float pr = rnd(0.f, 1.f);
        if (pr < 0.6f) { v[LVC_MINPITCH] = 0.f; v[LVC_MAXPITCH] = 0.f; }
        else if (pr < 0.85f) { const float d = rnd(50.f, 300.f); v[LVC_MINPITCH] = -d; v[LVC_MAXPITCH] = d; }
        else { v[LVC_MINPITCH] = rnd(-1200.f, 0.f); v[LVC_MAXPITCH] = rnd(0.f, 1200.f); }
        v[LVC_DUTY] = chance(0.6f) ? 1.f : rnd(0.6f, 1.f);
        v[LVC_FILLDUTY] = chance(0.5f) ? 1.f : rnd(0.4f, 1.f);
        v[LVC_FADE] = rndLog(0.5f, 15.f);
        v[LVC_SEED] = std::round(rnd(1.f, 16.f));
    }

    void randCrusher(float* v)
    {
        v[LVC_MINBITS] = rnd(3.f, 12.f);
        v[LVC_MAXBITS] = rnd(v[LVC_MINBITS], 16.f);
        v[LVC_MINFREQ] = rndLog(2000.f, 20000.f);
        v[LVC_MAXFREQ] = rndLog(v[LVC_MINFREQ], 44100.f);
    }

    void randComb(float* v)
    {
        if (v[LVC_DLYMODE] > 0.5f)
        {
            // echo: musical note values, moderate feedback
            static const float divs[6] = { 2.f, 3.f, 5.f, 6.f, 8.f, 9.f }; // 1/16 1/16D 1/8 1/8D 1/4 1/4D
            static const float divWeights[6] = { 1.f, 1.5f, 2.f, 3.f, 2.f, 1.f };
            v[LVC_DLYTIMEL] = divs[pick(divWeights, 6)];
            v[LVC_DLYTIMER] = divs[pick(divWeights, 6)];
            static const float stereoWeights[3] = { 1.f, 1.5f, 2.5f };
            v[LVC_DLYSTEREO] = static_cast<float>(pick(stereoWeights, 3));
            v[LVC_MINFEEDBACK] = rnd(0.05f, 0.45f);
            v[LVC_FEEDBACK] = rnd(v[LVC_MINFEEDBACK] + 0.05f, 0.85f);
            v[LVC_MINDLYMIX] = rnd(0.05f, 0.35f);
            v[LVC_DLYMIX] = rnd(v[LVC_MINDLYMIX] + 0.05f, 0.6f);
            v[LVC_DLYTONE] = rnd(0.1f, 0.7f);
            return;
        }
        v[LVC_TYPE] = chance(0.5f) ? 1.f : 0.f;
        v[LVC_MINFEEDBACK] = rnd(0.1f, 0.5f);
        v[LVC_FEEDBACK] = rnd(v[LVC_MINFEEDBACK] + 0.05f, 0.9f);
        v[LVC_MINDELAY] = rndLog(1.f, 20.f);
        v[LVC_MAXDELAY] = rndLog(v[LVC_MINDELAY], 40.f);
    }

    void randFilter(float* v)
    {
        v[LVC_LPMIN]  = rndLog(500.f, 8000.f);
        v[LVC_LPFREQ] = rndLog(v[LVC_LPMIN], 20000.f);
        if (chance(0.5f))
        {
            v[LVC_HPFREQ] = rndLog(20.f, 150.f);
            v[LVC_HPMAX]  = rndLog(v[LVC_HPFREQ], std::min(800.f, v[LVC_LPMIN] * 0.5f));
        }
        else
        {
            v[LVC_HPFREQ] = 20.f; // lowpass only
            v[LVC_HPMAX] = 20.f;
        }
        v[LVC_RESO] = rnd(0.f, 0.7f);
    }

    void randReverb(float* v)
    {
        v[LVC_RVCHANCE] = rnd(0.12f, 0.6f);
        v[LVC_RVSENDMIN] = rnd(0.2f, 0.6f);
        v[LVC_RVSENDMAX] = rnd(v[LVC_RVSENDMIN], 1.f);
        v[LVC_RVDECAYMIN] = rndLog(0.5f, 3.f);
        v[LVC_RVDECAYMAX] = rndLog(v[LVC_RVDECAYMIN], 8.f);
        v[LVC_RVSIZE] = rnd(0.3f, 0.95f);
        v[LVC_RVDAMP] = rnd(0.2f, 0.8f);
    }

    void randMaster(float* v)
    {
        v[LVC_LIMCEIL] = rnd(-3.f, -0.1f);
        v[LVC_LIMREL] = rndLog(30.f, 400.f);
        v[LVC_MIX] = chance(0.6f) ? 1.f : rnd(0.5f, 1.f);
        v[LVC_MASTERHPFREQ] = chance(0.5f) ? rndLog(30.f, 250.f) : 20.f;
        v[LVC_MASTERLPFREQ] = chance(0.5f) ? rndLog(4000.f, 18000.f) : 20000.f;
    }

    // key, region and engine stay: they belong to the track, not to the sound
    void randChroma(float* v)
    {
        static const int scales[] = { 0, 1, 4, 5, 6, 7, 9, 10, 11, 12, 14, 16, 17, 18, 19, 21, 24, 25, 26, 27, 28, 29 };
        v[LVC_CHSCALE] = static_cast<float>(scales[static_cast<int>(rnd(0.f, static_cast<float>(sizeof(scales) / sizeof(scales[0])) - 0.001f))]);
        v[LVC_CHCOLOR] = rnd(0.7f, 1.8f);
        static const float shifts[] = { -12.f, -7.f, -5.f, 5.f, 7.f, 12.f };
        v[LVC_CHPITCH] = chance(0.65f) ? 0.f : shifts[static_cast<int>(rnd(0.f, 5.999f))];
        v[LVC_CHGAIN] = 0.f;
        v[LVC_CHMORPH] = chance(0.25f) ? 1.f : 0.f;
        v[LVC_CHMORPHAMT] = rnd(0.2f, 0.7f);
        v[LVC_CHGATE] = chance(0.25f) ? 1.f : 0.f;
        v[LVC_CHGATETHR] = rnd(-70.f, -40.f);
    }

    enum DiceTarget { kDiceAll, kDiceSequence, kDiceAlgorithm, kDiceShape, kDiceEffects, kDiceCrusher, kDiceComb, kDiceFilter, kDiceReverb, kDiceMaster, kDiceChroma };

    void randomize(DiceTarget target)
    {
        float v[LVC_CONTROL_NR];
        std::memcpy(v, pv, sizeof(v));
        switch (target)
        {
        case kDiceAll:
        {
            // everything except arrangement / safety settings (fill mode, limiter, dry/wet)
            const int algo = static_cast<int>(rnd(0.f, kAlgoCount - 0.001f));
            selectAlgo(v, algo);
            randSequence(v);
            randAlgorithmParams(v, algo);
            randShape(v);
            v[LVC_CRUSHER] = chance(0.3f) ? 1.f : 0.f;
            v[LVC_COMB] = chance(0.25f) ? 1.f : 0.f;
            v[LVC_FILTER] = chance(0.35f) ? 1.f : 0.f;
            v[LVC_REVERB] = chance(0.25f) ? 1.f : 0.f;
            randReverb(v);
            randCrusher(v);
            randComb(v);
            randFilter(v);
            break;
        }
        case kDiceSequence:  randSequence(v); break;
        case kDiceAlgorithm: randAlgorithmParams(v, algoFromParams(pv)); break;
        case kDiceShape:     randShape(v); break;
        case kDiceEffects:   randCrusher(v); randComb(v); randFilter(v); break;
        case kDiceCrusher:   randCrusher(v); break;
        case kDiceComb:      randComb(v); break;
        case kDiceFilter:    randFilter(v); break;
        case kDiceReverb:    randReverb(v); break;
        case kDiceMaster:    randMaster(v); break;
        case kDiceChroma:    randChroma(v); break;
        }
        for (int i = 0; i < LVC_CONTROL_NR; ++i)
            v[i] = limit<float>(v[i], controlLimits[i].first, controlLimits[i].second);
        applyValues(v);
    }

    // ----------------------------------------------------------------------------------------------------------------
    // Dice widget: a die face that spins when rolled. Returns true when clicked.

    bool dice(ImDrawList* dl, const char* id, ImVec2 c, float size)
    {
        ImGui::PushID(id);
        ImGui::SetCursorScreenPos(ImVec2(c.x - size * 0.5f, c.y - size * 0.5f));
        const bool clicked = ImGui::InvisibleButton("##dice", ImVec2(size, size));
        const bool hov = ImGui::IsItemHovered();
        ImGuiStorage* st = ImGui::GetStateStorage();
        const ImGuiID kTime = ImGui::GetID("t"), kFace = ImGui::GetID("f");
        if (clicked)
        {
            st->SetFloat(kTime, static_cast<float>(ImGui::GetTime()));
            st->SetInt(kFace, 1 + static_cast<int>(rng() % 6));
        }
        ImGui::PopID();
        if (hov)
        {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            tooltip("Randomize");
        }

        const float age = static_cast<float>(ImGui::GetTime()) - st->GetFloat(kTime, -10.f);
        const float spin = age < 0.4f ? (1.f - age / 0.4f) : 0.f;
        const float ang = spin * spin * IM_PI * 1.5f;
        const int face = spin > 0.f ? 1 + static_cast<int>(age * 30.f) % 6 : st->GetInt(kFace, 5);
        const float h = size * 0.29f * (1.f + 0.12f * spin), rr = h * 0.32f;
        const float ca = std::cos(ang), sa = std::sin(ang);
        auto R = [&](float x, float y) { return ImVec2(c.x + x * ca - y * sa, c.y + x * sa + y * ca); };

        // rounded square as a convex polygon
        ImVec2 pts[24];
        int n = 0;
        const float cx[4] = { h - rr, -(h - rr), -(h - rr), h - rr }, cy[4] = { h - rr, h - rr, -(h - rr), -(h - rr) };
        for (int k = 0; k < 4; ++k)
            for (int j = 0; j < 6; ++j)
            {
                const float t = (k * 0.5f + j / 10.f) * IM_PI;
                pts[n++] = R(cx[k] + std::cos(t) * rr, cy[k] + std::sin(t) * rr);
            }
        const bool lit = hov || spin > 0.f;
        if (lit)
        {
            const int v0 = dl->VtxBuffer.Size;
            dl->AddConvexPolyFilled(pts, n, U32(P.a, 0.9f));
            ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, dl->VtxBuffer.Size, ImVec2(c.x - h, c.y - h),
                                                          ImVec2(c.x + h, c.y + h), U32(P.a), U32(P.b));
        }
        else
        {
            dl->AddConvexPolyFilled(pts, n, U32(P.text, 0.06f));
        }
        dl->AddPolyline(pts, n, U32(lit ? withA(P.onAccent, 0.6f) : P.textDim), ImDrawFlags_Closed, std::max(1.f, 1.3f * s));

        static const float pipX[6][6] = { {0}, {-1, 1}, {-1, 0, 1}, {-1, 1, -1, 1}, {-1, 1, 0, -1, 1}, {-1, 1, -1, 1, -1, 1} };
        static const float pipY[6][6] = { {0}, {-1, 1}, {-1, 0, 1}, {-1, -1, 1, 1}, {-1, -1, 0, 1, 1}, {-1, -1, 0, 0, 1, 1} };
        const float off = h * 0.5f, pr = std::max(1.f, h * 0.15f);
        for (int k = 0; k < face; ++k)
            dl->AddCircleFilled(R(pipX[face - 1][k] * off, pipY[face - 1][k] * off), pr,
                                U32(lit ? P.onAccent : P.text, lit ? 1.f : 0.85f), 10);
        return clicked;
    }

    // small die in the top-right corner of a panel
    bool panelDice(ImDrawList* dl, const char* id, ImVec2 panelA, ImVec2 panelB)
    {
        return dice(dl, id, ImVec2(panelB.x - 26.f * s, panelA.y + 21.f * s), 22.f * s);
    }

    // ----------------------------------------------------------------------------------------------------------------
    // Algorithm identity: color + glyph

    ImVec4 algoColor(int algo) const
    {
        algo = std::max(0, std::min(kNumAlgos - 1, algo));
        return hex(P.dark ? kAlgoColorsDark[algo] : kAlgoColorsLight[algo]);
    }

    // color for a fractional position along the selector (animates between neighbours)
    ImVec4 algoColorAt(float pos) const
    {
        const int i0 = std::max(0, std::min(kNumAlgos - 1, static_cast<int>(std::floor(pos))));
        const int i1 = std::min(kNumAlgos - 1, i0 + 1);
        return mix(algoColor(i0), algoColor(i1), std::max(0.f, std::min(1.f, pos - i0)));
    }

    // glyph centered on c, fitting in a (2r x 2r) box
    void drawAlgoIcon(ImDrawList* dl, int algo, ImVec2 c, float r, ImU32 col)
    {
        const float th = std::max(1.f, r * 0.2f);
        auto P2 = [&](float x, float y) { return ImVec2(c.x + x * r, c.y + y * r); };
        switch (algo)
        {
        case kAlgoCutProc11: // scissors
        {
            const float rr = 0.27f;
            dl->AddCircle(P2(-0.48f, 0.62f), rr * r, col, 14, th);
            dl->AddCircle(P2(0.48f, 0.62f), rr * r, col, 14, th);
            dl->AddLine(P2(-0.33f, 0.40f), P2(0.55f, -0.95f), col, th);
            dl->AddLine(P2(0.33f, 0.40f), P2(-0.55f, -0.95f), col, th);
            dl->AddCircleFilled(P2(0.f, -0.13f), th * 0.7f, col, 8);
            break;
        }
        case kAlgoWarpCut: // accelerating roll: slices getting closer together
        {
            static const float xs[6] = { -0.92f, -0.36f, 0.08f, 0.42f, 0.66f, 0.84f };
            for (int k = 0; k < 6; ++k)
            {
                const float hh = 0.85f - k * 0.07f;
                dl->AddLine(P2(xs[k], -hh), P2(xs[k], hh), col, th * (k < 3 ? 1.1f : 0.85f));
            }
            break;
        }
        case kAlgoSQPusher: // irregular square wave
        {
            const ImVec2 pts[] = { P2(-1.f, 0.5f), P2(-0.55f, 0.5f), P2(-0.55f, -0.6f), P2(-0.1f, -0.6f), P2(-0.1f, 0.5f),
                                   P2(0.18f, 0.5f), P2(0.18f, -0.6f), P2(0.45f, -0.6f), P2(0.45f, 0.5f), P2(1.f, 0.5f) };
            dl->AddPolyline(pts, IM_ARRAYSIZE(pts), col, 0, th);
            break;
        }
        case kAlgoEuclid: // euclidean necklace E(3,8)
        {
            const float rad = 0.72f;
            dl->AddCircle(c, rad * r, (col & ~IM_COL32_A_MASK) | (((col >> IM_COL32_A_SHIFT) & 0xFF) / 3 << IM_COL32_A_SHIFT),
                          24, std::max(1.f, th * 0.6f));
            for (int k = 0; k < 8; ++k)
            {
                const bool hit = k == 0 || k == 3 || k == 6;
                const float ang = -IM_PI * 0.5f + k * IM_PI / 4.f;
                const ImVec2 p(c.x + std::cos(ang) * rad * r, c.y + std::sin(ang) * rad * r);
                dl->AddCircleFilled(p, hit ? r * 0.26f : r * 0.1f, col, 10);
            }
            break;
        }
        case kAlgoGate: // gated pulses with a gap
        {
            static const float xs[5][2] = { { -1.f, -0.62f }, { -0.42f, -0.04f }, { 0.16f, 0.2f }, { 0.4f, 0.62f }, { 0.78f, 1.f } };
            static const bool open[5] = { true, true, false, true, true };
            for (int k = 0; k < 5; ++k)
            {
                if (open[k])
                    dl->AddRectFilled(P2(xs[k][0], -0.7f), P2(xs[k][1], 0.7f), col, r * 0.12f);
                else
                    dl->AddLine(P2(xs[k][0] - 0.12f, 0.7f), P2(xs[k][1] + 0.12f, 0.7f), col, th * 0.8f);
            }
            break;
        }
        case kAlgoRatchet: // growing saw teeth (build-up)
        default:
        {
            const ImVec2 pts[] = { P2(-1.f, 0.7f), P2(-0.4f, 0.25f), P2(-0.4f, 0.7f), P2(0.2f, -0.2f), P2(0.2f, 0.7f),
                                   P2(0.85f, -0.85f), P2(0.85f, 0.7f) };
            dl->AddPolyline(pts, IM_ARRAYSIZE(pts), col, 0, th);
            break;
        }
        }
    }


    // small flag drawn into [a, b]: Spain (red-yellow-red, 1:2:1) or the United Kingdom (Union Jack) for English
    void drawFlag(ImDrawList* dl, int lang, ImVec2 a, ImVec2 b, float alpha) const
    {
        auto col = [&](uint32_t rgb) { return U32(hex(rgb), alpha); };
        const float w = b.x - a.x, h = b.y - a.y;
        dl->PushClipRect(a, b, true);
        if (lang == kLangEs)
        {
            dl->AddRectFilled(a, b, col(0xAA151B));
            dl->AddRectFilled(ImVec2(a.x, a.y + h * 0.25f), ImVec2(b.x, a.y + h * 0.75f), col(0xF1BF00));
        }
        else
        {
            const ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
            dl->AddRectFilled(a, b, col(0x012169));
            // saltires: white, then the thinner red
            dl->AddLine(a, b, col(0xFFFFFF), h * 0.30f);
            dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, a.y), col(0xFFFFFF), h * 0.30f);
            dl->AddLine(a, b, col(0xC8102E), h * 0.10f);
            dl->AddLine(ImVec2(a.x, b.y), ImVec2(b.x, a.y), col(0xC8102E), h * 0.10f);
            // cross: white border, red centre
            dl->AddRectFilled(ImVec2(a.x, c.y - h * 0.18f), ImVec2(b.x, c.y + h * 0.18f), col(0xFFFFFF));
            dl->AddRectFilled(ImVec2(c.x - h * 0.18f, a.y), ImVec2(c.x + h * 0.18f, b.y), col(0xFFFFFF));
            dl->AddRectFilled(ImVec2(a.x, c.y - h * 0.10f), ImVec2(b.x, c.y + h * 0.10f), col(0xC8102E));
            dl->AddRectFilled(ImVec2(c.x - h * 0.10f, a.y), ImVec2(c.x + h * 0.10f, b.y), col(0xC8102E));
        }
        dl->PopClipRect();
        (void)w;
        dl->AddRect(a, b, U32(P.shadow, 0.5f * alpha), 1.5f * s, 0, 1.f);
    }

    void persistPrefs()
    {
        UIPrefs p;
        p.theme = themeIndex;
        p.dark = darkMode;
        p.width = lastSavedW;
        p.height = lastSavedH;
        p.author = authorName;
        p.crt = crtEnabled;
        p.lang = uiLang();
        p.favourites = favourites;
        p.hidden = hiddenFactory;
        savePrefs(p);
    }

    void setDarkMode(bool dark)
    {
        if (darkMode == dark)
            return;
        darkMode = dark;
        P.build(themeIndex, darkMode);
        applyImGuiStyle();
        // Light mode defaults to a clean, non-CRT look; switching back restores it.
        crtEnabled = darkMode;
        for (CrtScreen& sc : crtScreens)
            sc.history = false;
        persistPrefs();
    }

    // ----------------------------------------------------------------------------------------------------------------
    // Parameter helpers

    void setParam(uint32_t i, float v)
    {
        v = limit<float>(v, controlLimits[i].first, controlLimits[i].second);
        if (v == pv[i])
            return;
        pv[i] = v;
        touched[i] = true;
        setParameterValue(i, v);
    }

    void setParamGesture(uint32_t i, float v)
    {
        // Ableton ignores a begin/perform/end gesture collapsed into one message batch,
        // so one-shot parameter changes go through setParameterValue alone.
        setParam(i, v);
    }

    // the gate has its own switch; the other algorithms are values of LVC_CUTPROC
    void selectAlgo(int algo)
    {
        if (algo == kAlgoGate)
        {
            setParamGesture(LVC_GATE, 1.f);
            return;
        }
        setParamGesture(LVC_GATE, 0.f);
        setParamGesture(LVC_CUTPROC, paramFromAlgo(algo));
    }

    static void selectAlgo(float* v, int algo)
    {
        v[LVC_GATE] = algo == kAlgoGate ? 1.f : 0.f;
        if (algo != kAlgoGate)
            v[LVC_CUTPROC] = paramFromAlgo(algo);
    }

    // ---- trance gate pattern ----

    int gateSteps() const
    {
        return static_cast<int>(LVC_SUBDIV_OPTIONS[limit<int>(static_cast<int>(pv[LVC_SUBDIV] + 0.5f), 0, 6)]);
    }

    uint32_t gateDrawn() const { return gatePatternFromParams(pv[LVC_GATEPAT1], pv[LVC_GATEPAT2]); }

    // what the steps look like now: the drawn pattern, or in random mode the bar the gate is playing
    uint32_t gateShown() const
    {
        if (pv[LVC_GATEMODE] > 0.5f || vis == nullptr)
            return gateDrawn();
        return vis->gateMask.load(std::memory_order_relaxed);
    }

    // store a drawn pattern; drawing always switches the gate to pattern mode (random off)
    void gateSetPattern(uint32_t mask)
    {
        setParamGesture(LVC_GATEPAT1, static_cast<float>(mask & 0xFFFFu));
        setParamGesture(LVC_GATEPAT2, static_cast<float>((mask >> 16) & 0xFFFFu));
        setParamGesture(LVC_GATEMODE, 1.f);
    }

    // click / drag painting of steps, shared by the LIVE CUTS view and the algorithm panel.
    // The first step clicked decides whether the drag opens or mutes; the whole drag is one undo step.
    uint32_t gateTiesDrawn() const { return gatePatternFromParams(pv[LVC_GATETIE1], pv[LVC_GATETIE2]); }

    // ties in effect: only the drawn pattern has ties
    uint32_t gateTiesShown() const { return pv[LVC_GATEMODE] > 0.5f ? gateTiesDrawn() : 0u; }

    void gateSetTies(uint32_t t)
    {
        setParamGesture(LVC_GATETIE1, static_cast<float>(t & 0xFFFFu));
        setParamGesture(LVC_GATETIE2, static_cast<float>((t >> 16) & 0xFFFFu));
    }

    // Painting. A click opens / mutes one step on its own (muting breaks its ties). Dragging on from there paints
    // every step passed over; when opening, the painted steps are tied into one continuous slice.
    void gatePaint(int step, bool pressed)
    {
        if (step < 0 || step >= LVC_GATE_MAX_STEPS)
            return;
        uint32_t m = gateShown();
        uint32_t ties = gateTiesShown();
        const uint32_t m0 = m, t0 = ties;
        if (pressed)
        {
            gatePaintValue = ((m >> step) & 1u) ? 0 : 1;
            gatePaintLast = step;
            if (gatePaintValue) m |= 1u << step;
            else
            {
                m &= ~(1u << step);
                ties &= ~(1u << step);
                if (step > 0) ties &= ~(1u << (step - 1));
            }
        }
        else
        {
            if (gatePaintValue < 0 || step == gatePaintLast)
                return;
            const int lo = std::min(step, gatePaintLast), hi = std::max(step, gatePaintLast);
            for (int k = lo; k <= hi; ++k)
            {
                if (gatePaintValue)
                {
                    m |= 1u << k;
                    if (k < hi) ties |= 1u << k; // run on into the next painted step
                }
                else
                {
                    m &= ~(1u << k);
                    ties &= ~(1u << k);
                    if (k > 0) ties &= ~(1u << (k - 1));
                }
            }
            gatePaintLast = step;
        }
        if (m != m0 || pv[LVC_GATEMODE] <= 0.5f)
            gateSetPattern(m);
        if (ties != t0)
            gateSetTies(ties);
    }

    // ----------------------------------------------------------------------------------------------------------------
    // Fonts

    // layout scale from the current window size (preset browser is a dropdown popup now)
    float computeScale(float /*sideVisible*/ = 0.f) const
    {
        const float w = static_cast<float>(getWidth());
        const float h = static_cast<float>(getHeight());
        return std::max(0.5f, std::min(4.f, std::min(w / kBaseW, h / kBaseH)));
    }

    void buildFonts(float scale)
    {
        static const ImWchar ranges[] = { 0x0020, 0x00FF, 0x2013, 0x2026, 0 };

        ImGuiIO& io = ImGui::GetIO();
        io.Fonts->Clear();

        auto add = [&](const unsigned char* data, unsigned int size, float px) -> ImFont* {
            ImFontConfig cfg;
            cfg.FontDataOwnedByAtlas = false;
            cfg.OversampleH = 3;
            cfg.OversampleV = 1;
            cfg.PixelSnapH = false;
            return io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char*>(data), static_cast<int>(size),
                                                  std::round(px * scale), &cfg, ranges);
        };

        fBody  = add(NotoSansMedium_data, NotoSansMedium_size, 13.5f);
        fSmall = add(NotoSansMedium_data, NotoSansMedium_size, 11.f);
        fBold  = add(NotoSansBold_data,   NotoSansBold_size,   12.f);
        fLogo  = add(SpaceGroteskBold_data, SpaceGroteskBold_size, 24.f);
        io.Fonts->Build();
        io.FontDefault = fBody;

        fontBuiltScale = scale;
        fontAdj = 1.f;
    }

    // runs before the ImGui frame is started, with the GL context current
    void onDisplay() override
    {
        if (fontRebuildPending && context != nullptr)
        {
            fontRebuildPending = false;
            ImGui::SetCurrentContext(context);
           #if defined(DGL_USE_GLES2) || defined(DGL_USE_GLES3) || defined(DGL_USE_OPENGL3)
            ImGui_ImplOpenGL3_DestroyFontsTexture();
            buildFonts(fontWantedScale);
            ImGui_ImplOpenGL3_CreateFontsTexture();
           #else
            ImGui_ImplOpenGL2_DestroyFontsTexture();
            buildFonts(fontWantedScale);
            ImGui_ImplOpenGL2_CreateFontsTexture();
           #endif
        }
        UI::onDisplay();
    }

    void applyImGuiStyle()
    {
        ImGuiStyle& st = ImGui::GetStyle();
        st.WindowPadding = ImVec2(0, 0);
        st.WindowBorderSize = 0.f;
        st.PopupRounding = 12.f * s;
        st.PopupBorderSize = 1.f;
        st.AntiAliasedLines = true;
        st.AntiAliasedFill = true;
        st.Colors[ImGuiCol_WindowBg] = ImVec4(0, 0, 0, 0);
        st.Colors[ImGuiCol_PopupBg] = P.dark ? hex(0x1A1E2D, 0.98f) : hex(0xFFFFFF, 0.98f);
        st.Colors[ImGuiCol_Border] = P.panelBorder;
        st.Colors[ImGuiCol_Text] = P.text;
        st.Colors[ImGuiCol_NavHighlight] = ImVec4(0, 0, 0, 0);
        st.Colors[ImGuiCol_FrameBg] = P.inset;
        st.Colors[ImGuiCol_FrameBgHovered] = mix(P.inset, P.a, 0.12f);
        st.Colors[ImGuiCol_FrameBgActive] = mix(P.inset, P.a, 0.18f);
        st.Colors[ImGuiCol_TextSelectedBg] = withA(P.a, 0.4f);
        st.Colors[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
        st.Colors[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
        st.Colors[ImGuiCol_ScrollbarGrab] = withA(P.text, 0.15f);
        st.Colors[ImGuiCol_ScrollbarGrabHovered] = withA(P.text, 0.25f);
        st.Colors[ImGuiCol_ScrollbarGrabActive] = withA(P.a, 0.6f);
        st.ScrollbarSize = 8.f * s;
        st.ScrollbarRounding = 4.f * s;
        st.WindowRounding = 8.f * s;
    }

    // ----------------------------------------------------------------------------------------------------------------
    // Drawing primitives

    float fs(ImFont* f) const { return f->FontSize * fontAdj; }

    // both translate (see LiveCutLang.hpp), so labels are measured and drawn in the current language
    ImVec2 textSize(ImFont* f, const char* t) const
    {
        return f->CalcTextSizeA(fs(f), FLT_MAX, 0.f, tr(t));
    }

    void text(ImDrawList* dl, ImFont* f, ImVec2 pos, ImU32 col, const char* t)
    {
        dl->AddText(f, fs(f), ImVec2(std::round(pos.x), std::round(pos.y)), col, tr(t));
    }

    // ImGui::SetTooltip in the current language ("%s" tooltips translate their argument)
    // Shown only after the pointer has rested on the same thing for 3 seconds. "Same thing" = the same
    // tooltip text and the same item, requested every frame; a gap of a frame or moving away resets it.
    static bool tooltipDelayPassed(const char* fmt)
    {
        static const char* lastFmt = nullptr;
        static ImGuiID lastItem = 0;
        static int lastFrame = -10;
        static double since = 0.0;
        const int frame = ImGui::GetFrameCount();
        const ImGuiID item = ImGui::GetItemID();
        const double now = ImGui::GetTime();
        if (fmt != lastFmt || item != lastItem || frame > lastFrame + 1)
        {
            lastFmt = fmt;
            lastItem = item;
            since = now;
        }
        lastFrame = frame;
        return now - since >= 3.0;
    }

    static void tooltip(const char* fmt, ...)
    {
        if (! tooltipDelayPassed(fmt))
            return;
        va_list ap;
        va_start(ap, fmt);
        if (std::strcmp(fmt, "%s") == 0)
        {
            const char* arg = va_arg(ap, const char*);
            va_end(ap);
            ImGui::SetTooltip("%s", tr(arg));
            return;
        }
        ImGui::SetTooltipV(tr(fmt), ap);
        va_end(ap);
    }

    void textCentered(ImDrawList* dl, ImFont* f, ImVec2 center, ImU32 col, const char* t)
    {
        const ImVec2 sz = textSize(f, t);
        text(dl, f, ImVec2(center.x - sz.x * 0.5f, center.y - sz.y * 0.5f), col, t);
    }

    // Wordmark: the website's "hyperCut" camel-case lockup, set in Space Grotesk.
    // "hyper" is plain black/white for the active theme; "Cut" carries the six-stop hero gradient.
    float logoText(ImDrawList* dl, ImFont* f, ImVec2 pos, ImU32 plainCol) const
    {
        static const char hyper[6] = "hyper";
        static const char cut[4]   = "Cut";
        const float size = fs(f), scale = size / f->FontSize;
        const float tracking = -0.055f * size; // the website's -.055em hero tracking
        float x = pos.x;

        auto drawRun = [&](const char* text, int count, bool gradient) {
            for (int i = 0; i < count; ++i)
            {
                ImU32 col = plainCol;
                if (gradient)
                    col = U32(logoGradientAt((static_cast<float>(i) + 0.5f) / static_cast<float>(count)));
                char ch[2] = { text[i], '\0' };
                dl->AddText(f, size, ImVec2(x, pos.y), col, ch);
                x += f->GetCharAdvance(static_cast<ImWchar>(static_cast<unsigned char>(text[i]))) * scale + tracking;
            }
        };
        drawRun(hyper, 5, false);
        drawRun(cut, 3, true);
        return x - pos.x - tracking;
    }

    void textRight(ImDrawList* dl, ImFont* f, ImVec2 rightTop, ImU32 col, const char* t)
    {
        const ImVec2 sz = textSize(f, t);
        text(dl, f, ImVec2(rightTop.x - sz.x, rightTop.y), col, t);
    }

    static void gradRect(ImDrawList* dl, ImVec2 a, ImVec2 b, const ImVec4& c0, const ImVec4& c1,
                         float rounding, bool horizontal = false, ImDrawFlags flags = 0)
    {
        const int v0 = dl->VtxBuffer.Size;
        dl->AddRectFilled(a, b, U32(c0), rounding, flags);
        const int v1 = dl->VtxBuffer.Size;
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, v1, a, horizontal ? ImVec2(b.x, a.y) : ImVec2(a.x, b.y),
                                                      U32(withA(c0, 1.f)), U32(withA(c1, 1.f)));
    }

    // The website's `url(#hc-grad)`: one full sweep, shared by every accent control.
    // A single triangle strip carries the six-stop ramp, so rounded ends, transparency
    // and partial corner flags all keep the same spectrum.
    void gradRectTheme(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding,
                       float alpha = 1.f, bool vertical = false, ImDrawFlags flags = 0) const
    {
        const float w = b.x - a.x, h = b.y - a.y;
        if (w <= 0.f || h <= 0.f || alpha <= 0.f) return;
        const bool horizontal = ! vertical;
        const float span = horizontal ? w : h;
        const float start = horizontal ? a.x : a.y;
        const float rad = std::min(rounding, std::min(w, h) * 0.5f);

        ImDrawFlags cf = flags & ImDrawFlags_RoundCornersMask_;
        if (cf == 0) cf = ImDrawFlags_RoundCornersAll;
        const bool noRound = (cf & ImDrawFlags_RoundCornersNone) != 0;
        const bool rTL = ! noRound && (cf & ImDrawFlags_RoundCornersTopLeft) != 0;
        const bool rTR = ! noRound && (cf & ImDrawFlags_RoundCornersTopRight) != 0;
        const bool rBL = ! noRound && (cf & ImDrawFlags_RoundCornersBottomLeft) != 0;
        const bool rBR = ! noRound && (cf & ImDrawFlags_RoundCornersBottomRight) != 0;

        const int segs = std::max(4, std::min(128, static_cast<int>(span / std::max(1.f, s)) + 2));
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        dl->PrimReserve(segs * 6, (segs + 1) * 2);
        const ImDrawIdx base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
        for (int i = 0; i <= segs; ++i)
        {
            const float p = start + span * i / segs;
            const ImU32 col = U32(P.grad(i / static_cast<float>(segs)), alpha);
            float lo = 0.f, hi = 0.f;
            if (rad > 0.f)
            {
                if (horizontal)
                {
                    if (p < a.x + rad)
                    {
                        const float d = a.x + rad - p;
                        const float inset = rad - std::sqrt(std::max(0.f, rad * rad - d * d));
                        if (rTL) lo = std::max(lo, inset);
                        if (rBL) hi = std::max(hi, inset);
                    }
                    if (p > b.x - rad)
                    {
                        const float d = p - (b.x - rad);
                        const float inset = rad - std::sqrt(std::max(0.f, rad * rad - d * d));
                        if (rTR) lo = std::max(lo, inset);
                        if (rBR) hi = std::max(hi, inset);
                    }
                    dl->PrimWriteVtx(ImVec2(p, a.y + lo), uv, col);
                    dl->PrimWriteVtx(ImVec2(p, b.y - hi), uv, col);
                }
                else
                {
                    if (p < a.y + rad)
                    {
                        const float d = a.y + rad - p;
                        const float inset = rad - std::sqrt(std::max(0.f, rad * rad - d * d));
                        if (rTL) lo = std::max(lo, inset);
                        if (rTR) hi = std::max(hi, inset);
                    }
                    if (p > b.y - rad)
                    {
                        const float d = p - (b.y - rad);
                        const float inset = rad - std::sqrt(std::max(0.f, rad * rad - d * d));
                        if (rBL) lo = std::max(lo, inset);
                        if (rBR) hi = std::max(hi, inset);
                    }
                    dl->PrimWriteVtx(ImVec2(a.x + lo, p), uv, col);
                    dl->PrimWriteVtx(ImVec2(b.x - hi, p), uv, col);
                }
            }
            else if (horizontal)
            {
                dl->PrimWriteVtx(ImVec2(p, a.y), uv, col);
                dl->PrimWriteVtx(ImVec2(p, b.y), uv, col);
            }
            else
            {
                dl->PrimWriteVtx(ImVec2(a.x, p), uv, col);
                dl->PrimWriteVtx(ImVec2(b.x, p), uv, col);
            }
        }
        for (int i = 0; i < segs; ++i)
        {
            const ImDrawIdx q = static_cast<ImDrawIdx>(base + i * 2);
            dl->PrimWriteIdx(q); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 1)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 2));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 1)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 3)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 2));
        }
    }

    static void gradCircle(ImDrawList* dl, ImVec2 c, float r, const ImVec4& top, const ImVec4& bot)
    {
        const int v0 = dl->VtxBuffer.Size;
        dl->AddCircleFilled(c, r, U32(top), 48);
        const int v1 = dl->VtxBuffer.Size;
        ImGui::ShadeVertsLinearColorGradientKeepAlpha(dl, v0, v1, ImVec2(c.x, c.y - r), ImVec2(c.x, c.y + r),
                                                      U32(withA(top, 1.f)), U32(withA(bot, 1.f)));
    }

    // Full-spectrum band along an arc: vertex colours follow the sweep, so no two
    // knobs/ranges end up with a different pair of colours.
    void gradArcBand(ImDrawList* dl, ImVec2 c, float r0, float r1, float a0, float a1, float alpha = 1.f)
    {
        if (a1 - a0 <= 0.001f || alpha <= 0.f) return;
        const int segs = std::max(2, static_cast<int>((a1 - a0) / (IM_PI * 2.f) * 96.f) + 2);
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        dl->PrimReserve(segs * 6, (segs + 1) * 2);
        const ImDrawIdx base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
        for (int i = 0; i <= segs; ++i)
        {
            const float t = i / static_cast<float>(segs);
            const float a = a0 + (a1 - a0) * t;
            const float ca = std::cos(a), sa = std::sin(a);
            const ImU32 col = U32(P.grad(t), alpha);
            dl->PrimWriteVtx(ImVec2(c.x + ca * r1, c.y + sa * r1), uv, col);
            dl->PrimWriteVtx(ImVec2(c.x + ca * r0, c.y + sa * r0), uv, col);
        }
        for (int i = 0; i < segs; ++i)
        {
            const ImDrawIdx q = static_cast<ImDrawIdx>(base + i * 2);
            dl->PrimWriteIdx(q); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 1)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 2));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 1)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 3)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 2));
        }
    }

    void gradArc(ImDrawList* dl, ImVec2 c, float r, float a0, float a1, float thick, float alpha = 1.f)
    {
        if (a1 - a0 <= 0.001f || alpha <= 0.f) return;
        gradArcBand(dl, c, r - thick * 0.5f, r + thick * 0.5f, a0, a1, alpha);
        // round caps, like the website's stroke-linecap:round
        for (int end = 0; end < 2; ++end)
        {
            const float a = end ? a1 : a0;
            dl->AddCircleFilled(c + ImVec2(std::cos(a), std::sin(a)) * r, thick * 0.5f,
                                U32(P.grad(end ? 1.f : 0.f), alpha), 10);
        }
    }

    void glow(ImDrawList* dl, ImVec2 a, ImVec2 b, const ImVec4& col, float rounding, float strength = 1.f)
    {
        for (int i = 1; i <= 6; ++i)
        {
            const float g = i * 2.f * s;
            dl->AddRectFilled(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g),
                              U32(col, 0.045f * strength * (7 - i) / 6.f), rounding + g);
        }
    }

    // panel with title; returns content top-left y
    float panel(ImDrawList* dl, ImVec2 a, ImVec2 b, const char* title, const char* subtitle = nullptr, int subAlgo = -1)
    {
        // drop shadow
        for (int i = 1; i <= 4; ++i)
        {
            const float g = i * 2.5f * s;
            dl->AddRectFilled(ImVec2(a.x - g * 0.5f, a.y + g * 0.6f), ImVec2(b.x + g * 0.5f, b.y + g),
                              U32(P.shadow, 0.10f), 14.f * s + g);
        }
        dl->AddRectFilled(a, b, U32(mix(P.panelTop, P.panelBot, 0.5f)), 14.f * s);
        dl->AddRect(a, b, U32(P.panelBorder), 14.f * s, 0, 1.f);
        // top sheen
        dl->AddLine(ImVec2(a.x + 14.f * s, a.y + 1.f), ImVec2(b.x - 14.f * s, a.y + 1.f),
                    U32(P.dark ? hex(0xFFFFFF, 0.06f) : hex(0xFFFFFF, 0.9f)), 1.f);

        if (title != nullptr)
        {
            const float x = a.x + 16.f * s, y = a.y + 14.f * s;
            const float dotR = 3.f * s;
            const ImVec2 dc(x + dotR, y + fs(fBold) * 0.5f + 1.f * s);
            dl->AddCircleFilled(dc, dotR + 2.f * s, U32(P.a, 0.18f), 16);
            dl->AddCircleFilled(dc, dotR, U32(P.grad(0.3f)), 16);
            text(dl, fBold, ImVec2(x + dotR * 2.f + 8.f * s, y), U32(P.textDim), title);
            if (subtitle != nullptr)
            {
                float tx = x + dotR * 2.f + 8.f * s + textSize(fBold, title).x + 8.f * s;
                if (subAlgo >= 0)
                {
                    const ImVec4 ac = algoColor(subAlgo);
                    drawAlgoIcon(dl, subAlgo, ImVec2(tx + 6.f * s, y + fs(fBold) * 0.5f + 1.f * s), 6.f * s, U32(ac));
                    text(dl, fBold, ImVec2(tx + 17.f * s, y), U32(ac), subtitle);
                }
                else
                {
                    text(dl, fBold, ImVec2(tx, y), U32(P.grad(0.5f)), subtitle);
                }
            }
        }
        return a.y + 44.f * s;
    }

    void inset(ImDrawList* dl, ImVec2 a, ImVec2 b, float rounding, const ImVec4* fillOverride = nullptr)
    {
        dl->AddRectFilled(a, b, U32(fillOverride != nullptr ? *fillOverride : P.inset), rounding);
        dl->AddRect(a, b, U32(P.insetBorder), rounding, 0, 1.f);
    }

    void chip(ImDrawList* dl, ImVec2 rightTop, const char* label, const ImVec4& col, float& outLeft)
    {
        const ImVec2 sz = textSize(fSmall, label);
        const float padX = 8.f * s, h = sz.y + 6.f * s;
        const ImVec2 a(rightTop.x - sz.x - padX * 2.f, rightTop.y);
        const ImVec2 b(rightTop.x, rightTop.y + h);
        dl->AddRectFilled(a, b, U32(col, 0.14f), h * 0.5f);
        dl->AddRect(a, b, U32(col, 0.30f), h * 0.5f, 0, 1.f);
        text(dl, fSmall, ImVec2(a.x + padX, a.y + 3.f * s), U32(col), label);
        outLeft = a.x - 6.f * s;
    }

    // six-armed snowflake, used by the freeze tab and the frozen overlay
    void drawSnowflake(ImDrawList* dl, ImVec2 c, float r, ImU32 col, float thick = 1.f)
    {
        const float th = std::max(1.f, thick * s);
        for (int k = 0; k < 6; ++k)
        {
            const float ang = k * IM_PI / 3.f;
            const ImVec2 dir(std::cos(ang), std::sin(ang));
            const ImVec2 perp(-dir.y, dir.x);
            dl->AddLine(c, ImVec2(c.x + dir.x * r, c.y + dir.y * r), col, th);
            const ImVec2 base(c.x + dir.x * r * 0.55f, c.y + dir.y * r * 0.55f);
            for (int side = -1; side <= 1; side += 2)
                dl->AddLine(base, ImVec2(base.x + (dir.x * 0.5f + perp.x * 0.42f * side) * r,
                                         base.y + (dir.y * 0.5f + perp.y * 0.42f * side) * r), col, th);
        }
        dl->AddCircleFilled(c, std::max(1.f, r * 0.13f), col, 8);
    }

    // Freeze tab centred on the LIVE CUTS titlebar
    bool freezeTab(ImDrawList* dl, ImVec2 centre)
    {
        const bool on = pv[LVC_FREEZE] > 0.5f;
        const ImVec4 ice = P.dark ? hex(0xA8E8FF) : hex(0x247CA8);
        const float w = 104.f * s, h = 22.f * s;
        const ImVec2 a(centre.x - w * 0.5f, centre.y - h * 0.5f);
        const ImVec2 b(centre.x + w * 0.5f, centre.y + h * 0.5f);

        ImGui::PushID(9100 + static_cast<int>(LVC_FREEZE));
        ImGui::SetCursorScreenPos(a);
        const bool clicked = ImGui::InvisibleButton("##freezeTab", ImVec2(w, h));
        if (clicked)
            setParamGesture(LVC_FREEZE, on ? 0.f : 1.f);
        const bool hov = ImGui::IsItemHovered();
        const bool act = ImGui::IsItemActive();
        ImGui::PopID();

        const float rad = h * 0.5f;
        if (on)
        {
            dl->AddRectFilled(a, b, U32(ice, hov ? 0.28f : 0.21f), rad);
            dl->AddRect(a, b, U32(ice, 0.9f), rad, 0, 1.4f * s);
            dl->AddLine(ImVec2(a.x + 9.f * s, a.y + 1.f), ImVec2(b.x - 9.f * s, a.y + 1.f), U32(ice, 0.5f), 1.f);
        }
        else
        {
            dl->AddRectFilled(a, b, U32(P.track, hov ? 1.5f : 1.f), rad);
            dl->AddRect(a, b, U32(P.panelBorder), rad, 0, 1.f);
        }

        const ImVec2 ic(a.x + 13.f * s, centre.y);
        drawSnowflake(dl, ic, 5.2f * s, U32(on ? ice : (hov ? P.text : P.textDim), on ? 1.f : 0.9f), 1.1f);
        const char* label = on ? "FROZEN" : "FREEZE";
        const ImVec2 ts = textSize(fSmall, label);
        const float tx = a.x + 24.f * s + std::max(0.f, (w - 24.f * s - ts.x) * 0.5f);
        text(dl, fSmall, ImVec2(tx, centre.y - ts.y * 0.5f),
             U32(on ? ice : (hov ? P.text : P.textDim)), label);

        if (hov || act)
            tooltip("On the next bar line, capture the last two bars of the final output —\n"
                    "exactly what you just heard — and loop it verbatim. Click again to rejoin the host grid.");
        if (hov)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        return clicked;
    }

    // ----------------------------------------------------------------------------------------------------------------
    // Widgets

    // Rotary knob. Drag vertically (shift = fine), wheel, double-click resets.
    // filled ring segment between radii r0 and r1, angles a0..a1 (a triangle strip, so any angle works)
    static void arcBand(ImDrawList* dl, ImVec2 c, float r0, float r1, float a0, float a1, ImU32 col)
    {
        const int segs = std::max(2, static_cast<int>((a1 - a0) / (IM_PI * 2.f) * 64.f) + 2);
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        dl->PrimReserve(segs * 6, (segs + 1) * 2);
        const ImDrawIdx base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
        for (int i = 0; i <= segs; ++i)
        {
            const float a = a0 + (a1 - a0) * i / segs;
            const float ca = std::cos(a), sa = std::sin(a);
            dl->PrimWriteVtx(ImVec2(c.x + ca * r1, c.y + sa * r1), uv, col);
            dl->PrimWriteVtx(ImVec2(c.x + ca * r0, c.y + sa * r0), uv, col);
        }
        for (int i = 0; i < segs; ++i)
        {
            const ImDrawIdx q = static_cast<ImDrawIdx>(base + i * 2);
            dl->PrimWriteIdx(q); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 1)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 2));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 1)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 3)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 2));
        }
    }

    // modNorm >= 0: modulation drawn on the knob (0..1 of the knob's travel: how far it is pulled now); liveText replaces the value
    // text while the knob is not hovered or dragged. liveNorm >= 0 rotates the pointer to the value the DSP is using now;
    // when omitted, any live value published for this parameter is used automatically.
    void knob(ImDrawList* dl, uint32_t idx, const char* label, ImVec2 center, float radius, bool enabled = true,
              bool bipolar = false, float hitWidth = 0.f, float modNorm = -1.f, const char* liveText = nullptr,
              float liveNorm = -1.f)
    {
        ImGui::PushID(static_cast<int>(idx));
        const float hitW = hitWidth > 0.f ? std::max(radius * 2.f, hitWidth) : std::max(radius * 2.f, 56.f * s);
        const ImVec2 hitA(center.x - hitW * 0.5f, center.y - radius);
        ImGui::SetCursorScreenPos(hitA);
        ImGui::InvisibleButton("##knob", ImVec2(hitW, radius * 2.f + 32.f * s));

        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        ImGuiIO& io = ImGui::GetIO();

        if (ImGui::IsItemActivated())
        {
            editParameter(idx, true);
            dragNorm = toNorm(idx, pv[idx]);
        }

        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            setParam(idx, LVC_DEFAULTS[idx]);
            dragNorm = toNorm(idx, pv[idx]);
        }
        else if (active && (io.MouseDelta.y != 0.f || io.MouseDelta.x != 0.f))
        {
            const float sens = (io.KeyShift ? 0.0008f : 0.0045f) / s;
            dragNorm = std::max(0.f, std::min(1.f, dragNorm + (io.MouseDelta.x - io.MouseDelta.y) * sens));
            setParam(idx, fromNorm(idx, dragNorm));
        }
        else if (hovered && ! active && io.MouseWheel != 0.f)
        {
            const ParamSpec sp = specFor(idx);
            float n = toNorm(idx, pv[idx]);
            wheelEdit = true;
            if (sp.map == kMapInt)
            {
                const float range = controlLimits[idx].second - controlLimits[idx].first;
                setParamGesture(idx, pv[idx] + (io.MouseWheel > 0.f ? 1.f : -1.f) * (range > 0.f ? 1.f : 0.f));
            }
            else
            {
                n += io.MouseWheel * (io.KeyShift ? 0.005f : 0.03f);
                setParamGesture(idx, fromNorm(idx, n));
            }
        }

        if (ImGui::IsItemDeactivated())
            editParameter(idx, false);

        // ---- drawing ----
        const float alpha = enabled ? 1.f : 0.4f;
        const float norm = toNorm(idx, pv[idx]);
        const float a0 = IM_PI * 0.75f, a1 = IM_PI * 2.25f;
        const float av = a0 + (a1 - a0) * norm;
        const float trackR = radius;
        const float thick = std::max(2.f, 3.5f * s);

        // track
        dl->PathArcTo(center, trackR, a0, a1, 48);
        dl->PathStroke(U32(P.track, alpha), 0, thick);

        // value arc (gradient left -> right)
        float vs = a0, ve = av;
        if (bipolar)
        {
            const float mid = (a0 + a1) * 0.5f;
            vs = std::min(mid, av);
            ve = std::max(mid, av);
        }
        if (ve - vs > 0.01f)
        {
            if (hovered || active)
                gradArc(dl, center, trackR, vs, ve, thick * 3.f, 0.22f * alpha);
            gradArc(dl, center, trackR, vs, ve, thick, alpha);
        }

        // modulation: the reachable range (0 .. the knob's setting) as a soft glowing band, the part applied right now
        // as a brighter band with bloom, and a glowing point riding on it
        if (modNorm >= 0.f)
        {
            const float rOut = trackR + thick * 0.55f, rIn = trackR - thick * 2.7f, rMid = (rOut + rIn) * 0.5f;
            const float am = a0 + (a1 - a0) * std::min(1.f, modNorm);
            const ImVec4 mc = mix(P.c, P.text, P.dark ? 0.15f : 0.f);
            if (av - a0 > 0.01f)
            {
                // range: faint halo + band, both using the shared full spectrum
                gradArcBand(dl, center, rIn - thick * 1.0f, rOut + thick * 1.0f, a0, av, 0.09f * alpha);
                gradArcBand(dl, center, rIn, rOut, a0, av, 0.22f * alpha);
            }
            if (am - a0 > 0.01f)
            {
                // live: filled band, then bloom layers from wide and faint to a hot core
                gradArcBand(dl, center, rIn, rOut, a0, am, 0.55f * alpha);
                static const float widths[4] = { 5.2f, 3.3f, 1.9f, 0.95f };
                static const float alphas[4] = { 0.11f, 0.19f, 0.36f, 1.0f };
                for (int k = 0; k < 4; ++k)
                {
                    dl->PathArcTo(center, rMid, a0, am, 40);
                    dl->PathStroke(U32(k == 3 ? mix(mc, P.text, 0.35f) : mc, alphas[k] * alpha), 0, thick * widths[k]);
                }
            }
            // glowing point (only when the knob has some depth)
            if (av - a0 > 0.01f)
            {
                const ImVec2 mp(center.x + std::cos(am) * rMid, center.y + std::sin(am) * rMid);
                for (int k = 0; k < 4; ++k)
                    dl->AddCircleFilled(mp, thick * (3.0f - 0.6f * k), U32(mc, (0.10f + 0.14f * k) * alpha), 16);
                dl->AddCircleFilled(mp, thick * 0.65f, U32(mix(mc, P.text, 0.6f), alpha), 12);
            }
        }

        // body
        const float bodyR = radius * 0.70f;
        dl->AddCircleFilled(ImVec2(center.x, center.y + 2.f * s), bodyR + 1.f * s, U32(P.shadow, 0.8f * alpha), 40);
        gradCircle(dl, center, bodyR, withA(P.knobTop, alpha), withA(P.knobBot, alpha));
        dl->AddCircle(center, bodyR, U32(P.knobRim, alpha), 40, 1.f);

        // pointer: a parameter that moves on its own follows its live value, while the end dot stays
        // on the stored setting. While dragging, the pointer tracks the user instead.
        float ptrNorm = norm;
        if (liveNorm >= 0.f && ! active)
            ptrNorm = limit<float>(liveNorm, 0.f, 1.f);
        else if (modNorm < 0.f && ! active)
        {
            const float lv = currentParamValue(idx);
            if (lv >= 0.f) ptrNorm = toNorm(idx, lv);
        }
        const float avPtr = a0 + (a1 - a0) * ptrNorm;
        const ImVec2 dir(std::cos(avPtr), std::sin(avPtr));
        const ImVec2 p0(center.x + dir.x * bodyR * 0.30f, center.y + dir.y * bodyR * 0.30f);
        const ImVec2 p1(center.x + dir.x * bodyR * 0.82f, center.y + dir.y * bodyR * 0.82f);
        dl->AddLine(p0, p1, U32(std::fabs(ptrNorm - norm) < 0.001f ? P.text : P.c, alpha), std::max(1.5f, 2.2f * s));
        if (std::fabs(ptrNorm - norm) > 0.01f)
        {
            const ImVec2 lp(center.x + dir.x * trackR, center.y + dir.y * trackR);
            dl->AddCircleFilled(lp, thick * 1.5f, U32(P.c, 0.16f * alpha), 16);
            dl->AddCircleFilled(lp, thick * 0.55f, U32(P.c, alpha), 12);
        }

        // end dot on arc: the value that is stored in the patch
        const ImVec2 dot(center.x + std::cos(av) * trackR, center.y + std::sin(av) * trackR);
        dl->AddCircleFilled(dot, thick * 0.9f, U32(P.grad(norm), alpha), 16);
        if (active)
            dl->AddCircleFilled(dot, thick * 2.0f, U32(P.b, 0.25f), 16);

        // label + value
        char buf[32];
        formatValue(idx, pv[idx], buf, sizeof(buf));
        const bool showLive = liveText != nullptr && ! active && ! hovered;
        if (showLive)
            std::snprintf(buf, sizeof(buf), "%s", liveText);
        const float ly = center.y + radius + 7.f * s;
        textCentered(dl, fSmall, ImVec2(center.x, ly + fs(fSmall) * 0.5f), U32(P.textDim, alpha), label);
        textCentered(dl, fSmall, ImVec2(center.x, ly + fs(fSmall) * 1.55f),
                     (active || hovered) ? U32(P.grad(0.6f)) : (showLive ? U32(P.c, alpha) : U32(P.text, 0.85f * alpha)), buf);

        if (hovered || active)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        ImGui::PopID();
    }

    // Circular min/max knob for a pair of related parameters (a Serum-style modulation range).
    // The outer arc is the range the DSP picks from, its two ends are the min and max handles, and the
    // knob's pointer rotates to the value picked for the slice that is playing.
    void rangeKnob(ImDrawList* dl, uint32_t idxMin, uint32_t idxMax, const char* label, ImVec2 a, float width,
                   bool bipolar = false, bool enabled = true, float radius = 0.f, bool compact = false)
    {
        if (radius <= 0.f) radius = 14.f * s;
        const float alpha = enabled ? 1.f : 0.38f;
        const float fsh = fs(fSmall);
        // the knob sits in the middle of its row and the label + values go underneath it,
        // exactly like every other knob in the UI. Compact mode is for side-by-side groups:
        // it shows only the live value (the full range stays in the tooltip).
        const float rowH = radius * 2.f + 13.f * s + fsh * (compact ? 1.7f : 2.1f);
        const ImVec2 c(a.x + width * 0.5f, a.y + radius + 6.f * s);
        const float a0 = IM_PI * 0.75f, a1 = IM_PI * 2.25f, span = a1 - a0;
        const float trackR = radius, thick = std::max(1.5f, (compact ? 2.f : 2.8f) * s);

        ImGui::PushID(static_cast<int>(idxMin * 100 + idxMax));
        ImGui::SetCursorScreenPos(a);
        ImGui::InvisibleButton("##rangeKnob", ImVec2(width, rowH));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        const ImGuiIO& io = ImGui::GetIO();

        // Angle of the mouse around the knob, folded into the 270-degree arc. The small gap at the
        // top maps to whichever end of the arc is closer.
        auto mouseNorm = [&]() -> float {
            const float ang0 = std::atan2(io.MousePos.y - c.y, io.MousePos.x - c.x);
            float ang = ang0;
            if (ang < a0) ang += IM_PI * 2.f;
            if (ang > a1)
            {
                const float wrap = ang - IM_PI * 2.f;
                ang = std::fabs(wrap - a0) < std::fabs(ang - a1) ? a0 : a1;
            }
            return limit<float>((ang - a0) / span, 0.f, 1.f);
        };

        float nMin = toNorm(idxMin, pv[idxMin]);
        float nMax = toNorm(idxMax, pv[idxMax]);

        if (ImGui::IsItemActivated())
        {
            const float m = mouseNorm();
            const float d0 = std::fabs(m - nMin), d1 = std::fabs(m - nMax);
            rangeHandle = (std::fabs(d0 - d1) < 0.02f) ? (m <= (nMin + nMax) * 0.5f ? 0 : 1) : (d0 <= d1 ? 0 : 1);
            editParameter(idxMin, true);
            editParameter(idxMax, true);
        }

        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            setParam(idxMin, LVC_DEFAULTS[idxMin]);
            setParam(idxMax, LVC_DEFAULTS[idxMax]);
        }
        else if (active)
        {
            const float m = mouseNorm();
            if (rangeHandle == 0) setParam(idxMin, fromNorm(idxMin, std::min(m, nMax)));
            else                  setParam(idxMax, fromNorm(idxMax, std::max(m, nMin)));
        }
        else if (hovered && io.MouseWheel != 0.f)
        {
            const float m = mouseNorm();
            const uint32_t target = std::fabs(m - nMin) <= std::fabs(m - nMax) ? idxMin : idxMax;
            if (specFor(target).map == kMapInt)
            {
                const float spanVal = controlLimits[target].second - controlLimits[target].first;
                float v = pv[target] + (io.MouseWheel > 0.f ? 1.f : -1.f) * (spanVal > 0.f ? 1.f : 0.f);
                if (target == idxMin) v = std::min(v, pv[idxMax]);
                else                  v = std::max(v, pv[idxMin]);
                setParamGesture(target, v);
            }
            else
            {
                float n = toNorm(target, pv[target]) + io.MouseWheel * (io.KeyShift ? 0.005f : 0.03f);
                if (target == idxMin) n = std::min(n, nMax);
                else                  n = std::max(n, nMin);
                setParamGesture(target, fromNorm(target, n));
            }
        }

        if (ImGui::IsItemDeactivated())
        {
            editParameter(idxMin, false);
            editParameter(idxMax, false);
        }

        nMin = toNorm(idxMin, pv[idxMin]);
        nMax = toNorm(idxMax, pv[idxMax]);
        const float lo = std::min(nMin, nMax), hi = std::max(nMin, nMax);
        const float alo = a0 + span * lo, ahi = a0 + span * hi;

        // track
        dl->PathArcTo(c, trackR, a0, a1, 48);
        dl->PathStroke(U32(P.track, alpha), 0, thick);

        // integer steps and the centre mark of a bipolar range
        if (specFor(idxMin).map == kMapInt)
        {
            const int steps = static_cast<int>(controlLimits[idxMin].second - controlLimits[idxMin].first);
            for (int k = 0; k <= steps && steps > 0; ++k)
            {
                const float ang = a0 + span * k / static_cast<float>(steps);
                const ImVec2 p(static_cast<float>(std::cos(ang)), static_cast<float>(std::sin(ang)));
                dl->AddLine(c + p * (trackR + 2.f * s), c + p * (trackR + 4.f * s), U32(P.textFaint, alpha), 1.f);
            }
        }
        if (bipolar)
        {
            const float ang = (a0 + a1) * 0.5f;
            const ImVec2 p(static_cast<float>(std::cos(ang)), static_cast<float>(std::sin(ang)));
            dl->AddLine(c + p * (trackR - 3.f * s), c + p * (trackR + 3.f * s), U32(P.textFaint, alpha), 1.f);
        }

        // modulation range: a soft halo and a gradient band between the two handles
        const float rIn = trackR + (compact ? 1.5f : 2.f) * s;
        const float rOut = trackR + (compact ? 4.f : 7.f) * s;
        if (hi - lo > 0.002f)
        {
            gradArcBand(dl, c, rIn - 2.f * s, rOut + 2.f * s, alo, ahi, 0.10f * alpha);
            gradArcBand(dl, c, rIn, rOut, alo, ahi, (hovered || active ? 0.55f : 0.40f) * alpha);
        }
        else
        {
            const ImVec2 p(std::cos(alo), std::sin(alo));
            dl->AddCircleFilled(c + p * (rIn + rOut) * 0.5f, thick * 1.4f,
                                U32(P.grad((alo - a0) / span), 0.45f * alpha), 16);
        }

        // the value playing now, clamped to the range the user set. When audio hasn't published one
        // yet, the pointer rests in the middle of the range.
        const float cur = currentParamValue(idxMin);
        float live = cur >= 0.f ? toNorm(idxMin, cur) : (lo + hi) * 0.5f;
        live = limit<float>(live, lo, hi);
        const float angLive = a0 + span * live;
        const ImVec2 dirLive(std::cos(angLive), std::sin(angLive));

        // knob body + pointer
        const float bodyR = trackR * 0.66f;
        dl->AddCircleFilled(c + ImVec2(0.f, 1.5f * s), bodyR + 1.f * s, U32(P.shadow, 0.75f * alpha), 32);
        gradCircle(dl, c, bodyR, withA(P.knobTop, alpha), withA(P.knobBot, alpha));
        dl->AddCircle(c, bodyR, U32(P.knobRim, alpha), 32, 1.f);
        dl->AddLine(c + dirLive * (bodyR * 0.18f), c + dirLive * (bodyR * 0.84f),
                    U32(cur >= 0.f ? P.c : P.text, alpha), std::max(1.5f, 2.f * s));
        dl->AddCircleFilled(c, thick * 0.6f, U32(P.textDim, alpha), 12);

        // glowing bead riding the arc at the live value
        const ImVec2 bead = c + dirLive * (rOut + (compact ? 1.f : 2.f) * s);
        dl->AddCircleFilled(bead, thick * 2.2f, U32(P.c, 0.13f * alpha), 16);
        dl->AddCircleFilled(bead, thick * 0.85f, U32(P.c, alpha), 12);

        // the two handles, drawn last so they stay on top of the band
        for (int h = 0; h < 2; ++h)
        {
            const float n = h == 0 ? nMin : nMax;
            const float ang = a0 + span * n;
            const ImVec2 p = c + ImVec2(std::cos(ang), std::sin(ang)) * ((rIn + rOut) * 0.5f);
            const bool hot = active && rangeHandle == h;
            const ImVec4 col = h == 0 ? P.a : P.b;
            dl->AddCircleFilled(p, thick * (hot ? 3.0f : 2.1f), U32(col, (hot ? 0.30f : 0.16f) * alpha), 16);
            gradCircle(dl, p, thick * 1.25f, withA(P.knobTop, alpha), withA(P.knobBot, alpha));
            dl->AddCircle(p, thick * 1.25f, U32(col, alpha), 16, hot ? 2.f * s : 1.2f * s);
        }

        // label and readouts centred underneath the knob
        const float ly = c.y + radius + 6.f * s;
        textCentered(dl, fSmall, ImVec2(c.x, ly + fsh * 0.5f), U32(P.textDim, alpha), label);
        char bmin[24], bmax[24], range[72], bcur[24];
        formatCompact(idxMin, pv[idxMin], bmin, sizeof(bmin));
        formatCompact(idxMax, pv[idxMax], bmax, sizeof(bmax));
        if (std::strcmp(bmin, bmax) == 0) std::snprintf(range, sizeof(range), "%s", bmin);
        else std::snprintf(range, sizeof(range), "%s \xe2\x80\x93 %s", bmin, bmax); // en dash (UTF-8)
        char display[100];
        if (compact)
        {
            // in a group there is only room for one short number; the tooltip has the exact bounds
            if (cur >= 0.f)
            {
                formatCompact(idxMin, cur, bcur, sizeof(bcur));
                std::snprintf(display, sizeof(display), "%s", bcur);
            }
            else
                std::snprintf(display, sizeof(display), "%s", range);
        }
        else if (cur >= 0.f)
        {
            formatCompact(idxMin, cur, bcur, sizeof(bcur));
            std::snprintf(display, sizeof(display), "%s (%s)", range, bcur);
        }
        else
            std::snprintf(display, sizeof(display), "%s", range);
        textCentered(dl, fSmall, ImVec2(c.x, ly + fsh * 1.55f),
                     U32(hovered || active ? P.grad(0.6f) : (cur >= 0.f ? P.c : P.text), (hovered || active ? 1.f : 0.85f) * alpha), display);

        if (hovered || active)
        {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            char full[256];
            formatValue(idxMin, pv[idxMin], bmin, sizeof(bmin));
            formatValue(idxMax, pv[idxMax], bmax, sizeof(bmax));
            if (cur >= 0.f)
            {
                formatValue(idxMin, cur, bcur, sizeof(bcur));
                std::snprintf(full, sizeof(full), "%s: %s \xe2\x80\x93 %s (now %s)\nDrag either end of the arc, wheel to fine-tune, double-click to reset.",
                              label, bmin, bmax, bcur);
            }
            else
                std::snprintf(full, sizeof(full), "%s: %s \xe2\x80\x93 %s\nDrag either end of the arc, wheel to fine-tune, double-click to reset.",
                              label, bmin, bmax);
            tooltip("%s", full);
        }

        ImGui::PopID();
    }

    // Horizontal range control for the pitchmap's frequency region. The track is the log-frequency
    // spectrum the region selects, so the two handles slide along the same axis the analyser uses.
    void spectrumRangeSlider(ImDrawList* dl, uint32_t idxMin, uint32_t idxMax, const char* label,
                             ImVec2 a, float width, bool enabled = true)
    {
        const float alpha = enabled ? 1.f : 0.38f;
        const float fsh = fs(fSmall);
        const float trackY = a.y + 27.f * s;
        const float handleR = 6.f * s;
        const float x0 = a.x + handleR, x1 = a.x + width - handleR;
        const float rowH = 42.f * s + fsh * 2.1f;

        ImGui::PushID(static_cast<int>(idxMin * 100 + idxMax));
        ImGui::SetCursorScreenPos(a);
        ImGui::InvisibleButton("##spectrumRange", ImVec2(width, rowH));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        const ImGuiIO& io = ImGui::GetIO();

        float nMin = toNorm(idxMin, pv[idxMin]);
        float nMax = toNorm(idxMax, pv[idxMax]);
        auto mouseNorm = [&]() { return limit<float>((io.MousePos.x - x0) / (x1 - x0), 0.f, 1.f); };

        if (ImGui::IsItemActivated())
        {
            const float m = mouseNorm();
            rangeHandle = (std::fabs(m - nMin) <= std::fabs(m - nMax)) ? 0 : 1;
            editParameter(idxMin, true);
            editParameter(idxMax, true);
        }
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            setParam(idxMin, LVC_DEFAULTS[idxMin]);
            setParam(idxMax, LVC_DEFAULTS[idxMax]);
        }
        else if (active)
        {
            const float m = mouseNorm();
            if (rangeHandle == 0) setParam(idxMin, fromNorm(idxMin, std::min(m, nMax)));
            else                  setParam(idxMax, fromNorm(idxMax, std::max(m, nMin)));
        }
        else if (hovered && io.MouseWheel != 0.f)
        {
            const uint32_t target = std::fabs(mouseNorm() - nMin) <= std::fabs(mouseNorm() - nMax) ? idxMin : idxMax;
            const float v = pv[target] * std::pow(2.f, io.MouseWheel > 0.f ? 1.f / 12.f : -1.f / 12.f);
            if (target == idxMin) setParamGesture(idxMin, std::min(v, pv[idxMax] / 1.2f));
            else                  setParamGesture(idxMax, std::max(v, pv[idxMin] * 1.2f));
        }
        if (ImGui::IsItemDeactivated())
        {
            editParameter(idxMin, false);
            editParameter(idxMax, false);
        }

        nMin = toNorm(idxMin, pv[idxMin]);
        nMax = toNorm(idxMax, pv[idxMax]);

        // spectrum scale: decade labels and a small tick for every third octave
        static const float decades[3] = { 100.f, 1000.f, 10000.f };
        for (int k = 0; k < 3; ++k)
        {
            const float n = toNorm(idxMin, decades[k]);
            const float x = x0 + (x1 - x0) * n;
            char lb[16];
            if (decades[k] >= 1000.f) std::snprintf(lb, sizeof(lb), "%gk", decades[k] / 1000.f);
            else std::snprintf(lb, sizeof(lb), "%g", decades[k]);
            textCentered(dl, fSmall, ImVec2(x, a.y), U32(P.textFaint, 0.85f * alpha), lb);
            dl->AddLine(ImVec2(x, a.y + fsh + 2.f * s), ImVec2(x, a.y + fsh + 7.f * s), U32(P.textFaint, 0.5f * alpha), 1.f);
        }
        for (int k = 0; k <= 24; ++k)
        {
            const float x = x0 + (x1 - x0) * k / 24.f;
            dl->AddLine(ImVec2(x, trackY - 9.f * s), ImVec2(x, trackY - 6.f * s), U32(P.textFaint, 0.28f * alpha), 1.f);
        }

        // track and selected range
        const float th = 4.f * s;
        dl->AddRectFilled(ImVec2(x0 - handleR * 0.5f, trackY - th * 0.5f),
                          ImVec2(x1 + handleR * 0.5f, trackY + th * 0.5f), U32(P.track, alpha), th);
        const float loN = std::min(nMin, nMax), hiN = std::max(nMin, nMax);
        const float fx0 = x0 + (x1 - x0) * loN, fx1 = x0 + (x1 - x0) * hiN;
        if (hovered || active)
            dl->AddRectFilled(ImVec2(fx0, trackY - th * 1.5f), ImVec2(std::max(fx1, fx0 + 1.f), trackY + th * 1.5f),
                              U32(P.a, 0.18f * alpha), th * 1.5f);
        gradRectTheme(dl, ImVec2(fx0, trackY - th * 0.5f), ImVec2(std::max(fx1, fx0 + 1.f), trackY + th * 0.5f),
                      th * 0.5f, alpha);

        // handles
        for (int h = 0; h < 2; ++h)
        {
            const float n = h == 0 ? nMin : nMax;
            const ImVec2 c(x0 + (x1 - x0) * n, trackY);
            const bool hot = active && rangeHandle == h;
            dl->AddCircleFilled(ImVec2(c.x, c.y + 1.5f * s), handleR, U32(P.shadow, alpha), 24);
            gradCircle(dl, c, handleR, withA(P.knobTop, alpha), withA(P.knobBot, alpha));
            dl->AddCircle(c, handleR, U32(h == 0 ? P.a : P.b, (hot ? 1.f : 0.85f) * alpha), 24,
                          hot ? 2.2f * s : 1.6f * s);
            if (hot) dl->AddCircleFilled(c, handleR * 2.f, U32(h == 0 ? P.a : P.b, 0.15f * alpha), 24);
        }

        // the loudest note currently in the region, as a marker on the same spectrum
        const float cur = currentParamValue(idxMin);
        if (cur >= 0.f)
        {
            const float nc = limit<float>(toNorm(idxMin, cur), 0.f, 1.f);
            const float cx = x0 + (x1 - x0) * nc;
            dl->AddLine(ImVec2(cx, trackY - 7.f * s), ImVec2(cx, trackY + 7.f * s), U32(P.text, 0.9f * alpha), 2.f * s);
            dl->AddTriangleFilled(ImVec2(cx - 4.f * s, trackY - 13.f * s),
                                  ImVec2(cx + 4.f * s, trackY - 13.f * s),
                                  ImVec2(cx, trackY - 7.f * s), U32(P.a, alpha));
        }

        char bmin[24], bmax[24], range[72], bcur[24], display[100];
        formatCompact(idxMin, pv[idxMin], bmin, sizeof(bmin));
        formatCompact(idxMax, pv[idxMax], bmax, sizeof(bmax));
        if (std::strcmp(bmin, bmax) == 0) std::snprintf(range, sizeof(range), "%s", bmin);
        else std::snprintf(range, sizeof(range), "%s \xe2\x80\x93 %s", bmin, bmax);
        if (cur >= 0.f)
        {
            formatCompact(idxMin, cur, bcur, sizeof(bcur));
            std::snprintf(display, sizeof(display), "%s (%s)", range, bcur);
        }
        else
            std::snprintf(display, sizeof(display), "%s", range);
        textCentered(dl, fSmall, ImVec2(a.x + width * 0.5f, a.y + 38.f * s + fsh * 0.5f),
                     U32(P.textDim, alpha), label);
        textCentered(dl, fSmall, ImVec2(a.x + width * 0.5f, a.y + 38.f * s + fsh * 1.55f),
                     U32(hovered || active ? P.grad(0.6f) : (cur >= 0.f ? P.c : P.text),
                         (hovered || active ? 1.f : 0.85f) * alpha), display);

        if (hovered || active)
        {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            char full[256];
            formatValue(idxMin, pv[idxMin], bmin, sizeof(bmin));
            formatValue(idxMax, pv[idxMax], bmax, sizeof(bmax));
            if (cur >= 0.f)
            {
                formatValue(idxMin, cur, bcur, sizeof(bcur));
                std::snprintf(full, sizeof(full), "%s: %s \xe2\x80\x93 %s (now %s)\nDrag either edge, wheel to fine-tune, double-click to reset.",
                              label, bmin, bmax, bcur);
            }
            else
                std::snprintf(full, sizeof(full), "%s: %s \xe2\x80\x93 %s\nDrag either edge, wheel to fine-tune, double-click to reset.",
                              label, bmin, bmax);
            tooltip("%s", full);
        }

        ImGui::PopID();
    }

    // Horizontal range control for a min/max parameter pair on a linear axis. Both handles
    // can be dragged along the track; one tick is drawn per integer step.
    void rangeSlider(ImDrawList* dl, uint32_t idxMin, uint32_t idxMax, const char* label,
                     ImVec2 a, float width, bool enabled = true)
    {
        const float alpha = enabled ? 1.f : 0.38f;
        const float fsh = fs(fSmall);
        const float handleR = 6.f * s;
        const float x0 = a.x + handleR, x1 = a.x + width - handleR;
        const float trackY = a.y + fsh + 14.f * s;
        const float rowH = 56.f * s;

        ImGui::PushID(static_cast<int>(idxMin * 100 + idxMax));
        ImGui::SetCursorScreenPos(a);
        ImGui::InvisibleButton("##rangeSlider", ImVec2(width, rowH));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = ImGui::IsItemActive();
        const ImGuiIO& io = ImGui::GetIO();

        float nMin = toNorm(idxMin, pv[idxMin]);
        float nMax = toNorm(idxMax, pv[idxMax]);
        auto mouseNorm = [&]() { return limit<float>((io.MousePos.x - x0) / (x1 - x0), 0.f, 1.f); };

        if (ImGui::IsItemActivated())
        {
            const float m = mouseNorm();
            rangeHandle = (std::fabs(m - nMin) <= std::fabs(m - nMax)) ? 0 : 1;
            editParameter(idxMin, true);
            editParameter(idxMax, true);
        }
        if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            setParam(idxMin, LVC_DEFAULTS[idxMin]);
            setParam(idxMax, LVC_DEFAULTS[idxMax]);
        }
        else if (active)
        {
            const float m = mouseNorm();
            if (rangeHandle == 0) setParam(idxMin, fromNorm(idxMin, std::min(m, nMax)));
            else                  setParam(idxMax, fromNorm(idxMax, std::max(m, nMin)));
        }
        else if (hovered && io.MouseWheel != 0.f)
        {
            const float m = mouseNorm();
            const uint32_t target = std::fabs(m - nMin) <= std::fabs(m - nMax) ? idxMin : idxMax;
            float v = pv[target] + (io.MouseWheel > 0.f ? 1.f : -1.f);
            if (target == idxMin) v = std::min(v, pv[idxMax]);
            else                  v = std::max(v, pv[idxMin]);
            setParamGesture(target, v);
        }
        if (ImGui::IsItemDeactivated())
        {
            editParameter(idxMin, false);
            editParameter(idxMax, false);
        }

        nMin = toNorm(idxMin, pv[idxMin]);
        nMax = toNorm(idxMax, pv[idxMax]);

        // integer ticks along the track
        const int steps = static_cast<int>(controlLimits[idxMin].second - controlLimits[idxMin].first);
        for (int k = 0; k <= steps; ++k)
        {
            const float x = x0 + (x1 - x0) * (steps > 0 ? k / static_cast<float>(steps) : 0.f);
            dl->AddLine(ImVec2(x, trackY - 9.f * s), ImVec2(x, trackY - 6.f * s), U32(P.textFaint, 0.4f * alpha), 1.f);
            char lb[8];
            std::snprintf(lb, sizeof(lb), "%d", static_cast<int>(controlLimits[idxMin].first) + k);
            textCentered(dl, fSmall, ImVec2(x, trackY + 11.f * s + fsh * 0.5f), U32(P.textFaint, 0.8f * alpha), lb);
        }

        // track and selected range
        const float th = 6.f * s;
        dl->AddRectFilled(ImVec2(x0 - th * 0.5f, trackY - th * 0.5f),
                          ImVec2(x1 + th * 0.5f, trackY + th * 0.5f), U32(P.track, alpha), th * 0.5f);
        const float loN = std::min(nMin, nMax), hiN = std::max(nMin, nMax);
        const float fx0 = x0 + (x1 - x0) * loN, fx1 = x0 + (x1 - x0) * hiN;
        if (hovered || active)
            dl->AddRectFilled(ImVec2(fx0, trackY - th), ImVec2(std::max(fx1, fx0 + 1.f), trackY + th),
                              U32(P.a, 0.18f * alpha), th);
        gradRectTheme(dl, ImVec2(fx0, trackY - th * 0.5f), ImVec2(std::max(fx1, fx0 + 1.f), trackY + th * 0.5f),
                      th * 0.5f, alpha);

        // the value playing now, clamped to the selected range
        const float cur = currentParamValue(idxMin);
        if (cur >= 0.f)
        {
            const float nc = limit<float>(toNorm(idxMin, cur), loN, hiN);
            const float cx = x0 + (x1 - x0) * nc;
            dl->AddLine(ImVec2(cx, trackY - 8.f * s), ImVec2(cx, trackY + 8.f * s), U32(P.text, 0.9f * alpha), 2.f * s);
            dl->AddTriangleFilled(ImVec2(cx - 4.f * s, trackY - 14.f * s),
                                  ImVec2(cx + 4.f * s, trackY - 14.f * s),
                                  ImVec2(cx, trackY - 8.f * s), U32(P.a, alpha));
        }

        // handles
        for (int h = 0; h < 2; ++h)
        {
            const float n = h == 0 ? nMin : nMax;
            const ImVec2 c(x0 + (x1 - x0) * n, trackY);
            const bool hot = active && rangeHandle == h;
            dl->AddCircleFilled(ImVec2(c.x, c.y + 1.5f * s), handleR, U32(P.shadow, alpha), 24);
            gradCircle(dl, c, handleR, withA(P.knobTop, alpha), withA(P.knobBot, alpha));
            dl->AddCircle(c, handleR, U32(h == 0 ? P.a : P.b, (hot ? 1.f : 0.85f) * alpha), 24,
                          hot ? 2.2f * s : 1.6f * s);
            if (hot) dl->AddCircleFilled(c, handleR * 2.f, U32(h == 0 ? P.a : P.b, 0.15f * alpha), 24);
        }

        char bmin[24], bmax[24], range[72], bcur[24], display[100];
        formatCompact(idxMin, pv[idxMin], bmin, sizeof(bmin));
        formatCompact(idxMax, pv[idxMax], bmax, sizeof(bmax));
        if (std::strcmp(bmin, bmax) == 0) std::snprintf(range, sizeof(range), "%s", bmin);
        else std::snprintf(range, sizeof(range), "%s \xe2\x80\x93 %s", bmin, bmax);
        if (cur >= 0.f)
        {
            formatCompact(idxMin, cur, bcur, sizeof(bcur));
            std::snprintf(display, sizeof(display), "%s (%s)", range, bcur);
        }
        else
            std::snprintf(display, sizeof(display), "%s", range);
        text(dl, fSmall, ImVec2(a.x, a.y), U32(P.textDim, alpha), label);
        textRight(dl, fSmall, ImVec2(a.x + width, a.y),
                  U32(hovered || active ? P.grad(0.6f) : (cur >= 0.f ? P.c : P.text), alpha), display);

        if (hovered || active)
        {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
            char full[256];
            formatValue(idxMin, pv[idxMin], bmin, sizeof(bmin));
            formatValue(idxMax, pv[idxMax], bmax, sizeof(bmax));
            if (cur >= 0.f)
            {
                formatValue(idxMin, cur, bcur, sizeof(bcur));
                std::snprintf(full, sizeof(full), "%s: %s \xe2\x80\x93 %s (now %s)\nDrag either handle, wheel to fine-tune, double-click to reset.",
                              label, bmin, bmax, bcur);
            }
            else
                std::snprintf(full, sizeof(full), "%s: %s \xe2\x80\x93 %s\nDrag either handle, wheel to fine-tune, double-click to reset.",
                              label, bmin, bmax);
            tooltip("%s", full);
        }

        ImGui::PopID();
    }

    // Segmented control for an enumerated/integer parameter. When `values` is supplied the labels map to
    // those parameter values (the gate's musical RATE names map onto subdivision indices). The selected
    // highlight glides to its new segment instead of jumping.
    bool segmented(ImDrawList* dl, uint32_t idx, const char* const* labels, int count, ImVec2 a, ImVec2 b,
                   bool enabled = true, const bool* marks = nullptr, const int* values = nullptr, int animKey = 0)
    {
        ImGui::PushID(static_cast<int>(idx) + 5000);
        ImGui::PushID(animKey);
        const float rounding = (b.y - a.y) * 0.32f;
        inset(dl, a, b, rounding);
        const float pad = 3.f * s;
        const float w = (b.x - a.x - pad * 2.f) / std::max(1, count);
        const float alpha = enabled ? 1.f : 0.5f;
        const float first = controlLimits[idx].first;

        auto selectedIndex = [&]() {
            const int raw = static_cast<int>(std::round(pv[idx] - first));
            if (values == nullptr) return limit<int>(raw, 0, count - 1);
            for (int i = 0; i < count; ++i)
                if (values[i] == raw) return i;
            return 0;
        };

        bool clicked = false;
        std::vector<bool> hovered(std::max(1, count), false);
        for (int i = 0; i < count; ++i)
        {
            const ImVec2 ia(a.x + pad + w * i, a.y + pad);
            const ImVec2 ib(ia.x + w, b.y - pad);
            ImGui::PushID(i);
            ImGui::SetCursorScreenPos(ia);
            if (ImGui::InvisibleButton("##seg", ImVec2(w, ib.y - ia.y)))
            {
                setParamGesture(idx, values == nullptr ? first + static_cast<float>(i) : static_cast<float>(values[i]));
                clicked = true;
            }
            hovered[i] = ImGui::IsItemHovered();
            ImGui::PopID();
        }

        const int cur = selectedIndex();
        const int slot = limit<int>(static_cast<int>(idx) + animKey * static_cast<int>(LVC_CONTROL_NR),
                                    0, static_cast<int>(LVC_CONTROL_NR) * 2 - 1);
        float& pos = segSelPos[slot];
        if (! segSelInit[slot]) { pos = static_cast<float>(cur); segSelInit[slot] = true; }
        else
        {
            const float dt = limit<float>(ImGui::GetIO().DeltaTime, 1.f / 240.f, 0.1f);
            pos += (1.f - std::exp(-12.f * dt)) * (static_cast<float>(cur) - pos);
        }

        // hover backgrounds first, then the single highlight that slides between segments
        for (int i = 0; i < count; ++i)
        {
            if (! hovered[i] || i == cur) continue;
            const ImVec2 ia(a.x + pad + w * i, a.y + pad);
            const ImVec2 ib(ia.x + w, b.y - pad);
            dl->AddRectFilled(ia, ib, U32(P.text, 0.06f), rounding - pad * 0.5f);
        }
        const ImVec2 ha(a.x + pad + w * pos, a.y + pad);
        const ImVec2 hb(ha.x + w, b.y - pad);
        const float hr = rounding - pad * 0.5f;
        // softer fill under the label so the selected value stays readable
        gradRectTheme(dl, ha, hb, hr, 0.60f * alpha);

        for (int i = 0; i < count; ++i)
        {
            const ImVec2 ia(a.x + pad + w * i, a.y + pad);
            const ImVec2 ib(ia.x + w, b.y - pad);
            const bool isCur = i == cur;
            textCentered(dl, fBold, ImVec2((ia.x + ib.x) * 0.5f, (ia.y + ib.y) * 0.5f),
                         U32(isCur ? P.onAccent : (hovered[i] ? P.text : P.textDim), alpha), labels[i]);
            if (marks != nullptr && marks[i])
                dl->AddCircleFilled(ImVec2((ia.x + ib.x) * 0.5f, ib.y - 3.5f * s), 1.8f * s,
                                    isCur ? U32(P.onAccent, alpha) : U32(P.c, alpha), 8);
            if (hovered[i])
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        }
        ImGui::PopID();
        ImGui::PopID();
        return clicked;
    }

    // Pill on/off switch for a boolean parameter
    bool toggle(ImDrawList* dl, uint32_t idx, ImVec2 a)
    {
        ImGui::PushID(static_cast<int>(idx) + 9000);
        const float w = 38.f * s, h = 21.f * s;
        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##tog", ImVec2(w, h)))
            setParamGesture(idx, pv[idx] > 0.5f ? 0.f : 1.f);
        const bool hovered = ImGui::IsItemHovered();
        const bool on = pv[idx] > 0.5f;
        const ImVec2 b(a.x + w, a.y + h);
        const float tr = h * 0.5f;

        if (on)
            gradRectTheme(dl, a, b, tr);
        else
        {
            dl->AddRectFilled(a, b, U32(P.track, hovered ? 1.6f : 1.f), tr);
            dl->AddRect(a, b, U32(P.panelBorder), tr, 0, 1.f);
        }
        const float r = h * 0.5f - 3.f * s;
        const ImVec2 c(on ? b.x - h * 0.5f : a.x + h * 0.5f, a.y + h * 0.5f);
        dl->AddCircleFilled(ImVec2(c.x, c.y + 1.f * s), r, U32(P.shadow), 20);
        dl->AddCircleFilled(c, r, on ? U32(P.onAccent) : U32(P.dark ? hex(0xC9CEDB) : hex(0xFFFFFF)), 20);
        if (hovered)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::PopID();
        return on;
    }

    // ----------------------------------------------------------------------------------------------------------------
    // Sections

    void drawBackground(ImDrawList* dl, float W, float H)
    {
        // flat: one colour between the theme's top and bottom background tones, no glows
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), U32(mix(P.bgTop, P.bgBot, 0.5f)));
    }

    // small square icon button frame; returns hovered
    bool iconButtonFrame(ImDrawList* dl, ImVec2 a, ImVec2 b, bool hov, bool enabled = true)
    {
        const float r = 9.f * s;
        dl->AddRectFilled(a, b, U32(P.text, ! enabled ? 0.02f : (hov ? 0.10f : 0.05f)), r);
        dl->AddRect(a, b, U32(P.panelBorder), r, 0, 1.f);
        return hov;
    }

    void drawUndoIcon(ImDrawList* dl, ImVec2 c, bool redoIcon, ImU32 col, float scale = 1.f)
    {
        const float r = 6.f * scale * s, th = 1.6f * s;
        const float m = redoIcon ? -1.f : 1.f; // mirror for redo
        ImVec2 pts[16];
        const float a0 = IM_PI * 1.05f, a1 = IM_PI * 2.3f;
        for (int k = 0; k < 16; ++k)
        {
            const float t = a0 + (a1 - a0) * k / 15.f;
            pts[k] = ImVec2(c.x + m * std::cos(t) * r, c.y + 1.5f * scale * s + std::sin(t) * r);
        }
        dl->AddPolyline(pts, 16, col, 0, th);
        // arrow head at the start of the arc, pointing back along it
        const ImVec2 p = pts[0];
        const ImVec2 d(m * std::sin(a0), -std::cos(a0));
        const ImVec2 n(-d.y, d.x);
        const float h4 = 4.f * scale * s, h1 = 1.f * scale * s, h3 = 3.5f * scale * s;
        dl->AddTriangleFilled(ImVec2(p.x + d.x * h4, p.y + d.y * h4),
                              ImVec2(p.x - d.x * h1 + n.x * h3, p.y - d.y * h1 + n.y * h3),
                              ImVec2(p.x - d.x * h1 - n.x * h3, p.y - d.y * h1 - n.y * h3), col);
    }

    // ----------------------------------------------------------------------------------------------------------------
    // Logo sparks: every audible chop kicks a bar of the logo and throws sparks out of it. Faster chops throw them
    // harder and twinkle them faster; the bloom around the mark follows the chop speed.

    struct Spark
    {
        float x, y, vx, vy;
        float life, maxLife; // seconds left / total
        float size, phase, spin;
        int col;
    };
    static constexpr int kMaxSparks = 240;
    Spark sparks[kMaxSparks] {};
    int numSparks = 0;
    uint32_t lastChopCount = 0;
    bool chopSeen = false;
    float chopEnergy = 0.f;   // 0 (slow / stopped) .. 1 (fast stutters), smoothed
    float logoKick[6] {};
    float sparkCarry = 0.f;
    int lastKickBar = -1;
    float sparkTime = 0.f;

    void spawnSpark(float x, float y, float vx, float vy, float life, float size, int col)
    {
        int slot = numSparks;
        if (numSparks < kMaxSparks)
            ++numSparks;
        else
        {
            slot = 0; // pool full: recycle the spark closest to dying
            for (int i = 1; i < kMaxSparks; ++i)
                if (sparks[i].life < sparks[slot].life) slot = i;
        }
        Spark& p = sparks[slot];
        p.x = x; p.y = y; p.vx = vx; p.vy = vy;
        p.life = p.maxLife = life;
        p.size = size;
        p.phase = rnd(0.f, 6.2832f);
        p.spin = rnd(-2.5f, 2.5f);
        p.col = col;
    }

    void updateLogoSparks(float x, float cy, float bw, float gap, const float* heights)
    {
        const float dt = std::max(0.f, std::min(0.05f, ImGui::GetIO().DeltaTime));
        sparkTime += dt;

        // new chops since the last frame
        int chops = 0;
        float amp = 1.f, chopSec = 0.f;
        if (vis != nullptr)
        {
            const uint32_t c = vis->chopCount.load(std::memory_order_acquire);
            if (chopSeen)
                chops = static_cast<int>(std::min<uint32_t>(c - lastChopCount, 8u));
            chopSeen = true;
            lastChopCount = c;
            chopSec = vis->chopSeconds.load(std::memory_order_relaxed);
            amp = limit<float>(vis->chopAmp.load(std::memory_order_relaxed), 0.2f, 1.f);
        }

        // speed: 2 chops/s (half notes at 120) = 0 .. 32 chops/s (1/64 stutters) = 1
        if (chops > 0 && chopSec > 1e-4f)
        {
            const float target = limit<float>(std::log2(1.f / chopSec / 2.f) / 4.f, 0.f, 1.f);
            chopEnergy += (target - chopEnergy) * (target > chopEnergy ? 0.6f : 0.25f);
        }
        else
            chopEnergy *= std::exp(-dt * 1.2f); // no chops: calm down
        for (int i = 0; i < 6; ++i)
            logoKick[i] *= std::exp(-dt * (9.f + 10.f * chopEnergy));

        for (int n = 0; n < chops; ++n)
        {
            int bar = static_cast<int>(rnd(0.f, 5.999f));
            if (bar == lastKickBar) bar = (bar + 1 + static_cast<int>(rnd(0.f, 4.999f))) % 6;
            lastKickBar = bar;
            logoKick[bar] = std::max(logoKick[bar], amp);

            // fewer but faster sparks per chop as the chops speed up (keeps the density musical)
            sparkCarry += (6.5f - 4.5f * chopEnergy) * (0.4f + 0.6f * amp);
            const float bh = 30.f * s * heights[bar];
            const float bx = x + bar * (bw + gap) + bw * 0.5f;
            const float speed = (55.f + 150.f * chopEnergy) * s;
            while (sparkCarry >= 1.f)
            {
                sparkCarry -= 1.f;
                // out of the bar's ends and sides, leaning right over the wordmark
                const float along = rnd(-0.5f, 0.5f);
                const float py = cy + along * bh;
                const float ang = rnd(0.f, 6.2832f);
                const float v = speed * rnd(0.35f, 1.f);
                float vx = std::cos(ang) * v + rnd(10.f, 45.f) * s;
                float vy = std::sin(ang) * v * 0.8f + along * 50.f * s;
                const int col = chance(0.75f) ? bar : (bar + (chance(0.5f) ? 1 : 5)) % 6;
                spawnSpark(bx + rnd(-0.5f, 0.5f) * bw, py, vx, vy,
                           rnd(0.45f, 1.05f) * (1.1f - 0.35f * chopEnergy),
                           rnd(0.9f, 1.8f) * s * (0.8f + 0.4f * amp), col);
            }
        }

        // drift: drag, a little buoyancy, and a slight shimmer sideways
        const float drag = std::exp(-dt * 2.6f);
        for (int i = 0; i < numSparks;)
        {
            Spark& p = sparks[i];
            p.life -= dt;
            if (p.life <= 0.f)
            {
                p = sparks[--numSparks];
                continue;
            }
            p.vx *= drag;
            p.vy = p.vy * drag - 14.f * s * dt;
            p.x += p.vx * dt;
            p.y += p.vy * dt;
            ++i;
        }
    }

    void drawLogoSparks(ImDrawList* dl)
    {
        if (numSparks == 0)
            return;
        const ImVec4 white = hex(0xFFFFFF);
        const float twinkleHz = 9.f + 16.f * chopEnergy;
        const float haloA = P.dark ? 1.f : 0.7f;
        // halos first, so every spark's bloom sits under all the cores
        for (int i = 0; i < numSparks; ++i)
        {
            const Spark& p = sparks[i];
            const float t = p.life / p.maxLife;                         // 1 -> 0
            const float a = std::min(1.f, (1.f - t) * 12.f) * t * t;     // quick fade-in, soft fade-out
            const float tw = 0.6f + 0.4f * std::sin(p.phase + sparkTime * twinkleHz);
            const ImVec4& c = kLogoRainbow[p.col];
            const float r = p.size;
            dl->AddCircleFilled(ImVec2(p.x, p.y), r * 5.2f, U32(c, 0.05f * a * tw * haloA), 14);
            dl->AddCircleFilled(ImVec2(p.x, p.y), r * 3.2f, U32(c, 0.11f * a * tw * haloA), 12);
            dl->AddCircleFilled(ImVec2(p.x, p.y), r * 1.9f, U32(c, 0.26f * a * haloA), 10);
        }
        for (int i = 0; i < numSparks; ++i)
        {
            const Spark& p = sparks[i];
            const float t = p.life / p.maxLife;
            const float a = std::min(1.f, (1.f - t) * 12.f) * t;
            const float tw = 0.5f + 0.5f * std::sin(p.phase + sparkTime * twinkleHz);
            const ImVec4 core = P.dark ? mix(kLogoRainbow[p.col], white, 0.7f) : kLogoRainbow[p.col];
            const ImVec2 c(p.x, p.y);
            const float r = p.size;
            dl->AddCircleFilled(c, r * 0.9f, U32(core, a), 8);

            // four-point star glint, rotating slowly, flaring with the twinkle
            const float L = r * (2.2f + 3.2f * tw * t), w = r * 0.42f;
            const float ang = p.phase + p.spin * (p.maxLife - p.life);
            const float ca = std::cos(ang), sa = std::sin(ang);
            const ImU32 rc = U32(core, a * (0.35f + 0.65f * tw));
            for (int k = 0; k < 2; ++k)
            {
                const float dx = k == 0 ? ca : -sa, dy = k == 0 ? sa : ca; // ray direction
                const float nx = -dy, ny = dx;                             // its normal
                dl->AddQuadFilled(ImVec2(c.x + dx * L, c.y + dy * L), ImVec2(c.x + nx * w, c.y + ny * w),
                                  ImVec2(c.x - dx * L, c.y - dy * L), ImVec2(c.x - nx * w, c.y - ny * w), rc);
            }
        }
    }

    void drawHeader(ImDrawList* dl, float W, float pad)
    {
        const float top = pad, h = 52.f * s;
        const float cy = top + h * 0.5f;

        // ---- logo: six bars in the "present" rainbow palette; "hyper" is plain, "Cut" is the gradient ----
        {
            const float x = pad + 4.f * s;
            const float bw = 4.f * s, gap = 3.f * s;
            const float heights[6] = { 0.45f, 0.9f, 0.6f, 1.f, 0.75f, 0.35f };
            updateLogoSparks(x, cy, bw, gap, heights);
            for (int i = 0; i < 6; ++i)
            {
                // each chop kicks one bar: it jumps, brightens and blooms
                const float k = logoKick[i];
                const float bh = 30.f * s * heights[i] * (1.f + 0.32f * k);
                const float bx = x + i * (bw + gap);
                const ImVec2 ba(bx, cy - bh * 0.5f), bb(bx + bw, cy + bh * 0.5f);
                const float bloom = std::min(1.f, 0.85f * k + 0.35f * chopEnergy);
                if (bloom > 0.01f)
                    for (int g = 1; g <= 5; ++g)
                    {
                        const float e = g * 1.6f * s;
                        dl->AddRectFilled(ImVec2(ba.x - e, ba.y - e), ImVec2(bb.x + e, bb.y + e),
                                          U32(kLogoRainbow[i], (P.dark ? 0.10f : 0.07f) * bloom * (6 - g) / 5.f), bw * 0.5f + e);
                    }
                const ImVec4 bc = mix(kLogoRainbow[i], hex(0xFFFFFF), P.dark ? 0.45f * k : 0.15f * k);
                dl->AddRectFilled(ba, bb, U32(bc), bw * 0.5f);
            }

            const float tx = x + 6 * (bw + gap) + 10.f * s;
            const float ty = cy - fs(fLogo) * 0.5f - 6.f * s;
            const ImU32 plainLogo = U32(P.dark ? hex(0xFFFFFF) : hex(0x000000));
            const float logoW = logoText(dl, fLogo, ImVec2(tx, ty), plainLogo);

            static const char subtitle[] = "BEAT SLICER  \xc2\xb7  v" HYPERCUT_DISPLAY_VERSION;
            const ImVec2 subSz = fSmall->CalcTextSizeA(fs(fSmall), FLT_MAX, 0.f, subtitle);
            text(dl, fSmall, ImVec2(tx + (logoW - subSz.x) * 0.5f, ty + fs(fLogo) - 3.f * s),
                 U32(P.textDim), subtitle);
            drawLogoSparks(dl);
        }

        // ---- algorithm selector (centered) ----
        {
            const float bw = 96.f * s, bh = 40.f * s, gap = 4.f * s, padIn = 4.f * s;
            const float totalW = bw * kNumAlgos + gap * (kNumAlgos - 1) + padIn * 2.f;
            const ImVec2 ca(W * 0.5f - totalW * 0.5f, cy - bh * 0.5f - padIn);
            const ImVec2 cb(ca.x + totalW, cy + bh * 0.5f + padIn);
            inset(dl, ca, cb, 14.f * s);

            const int cur = algoFromParams(pv);
            const float dt = ImGui::GetIO().DeltaTime;
            if (algoAnim < 0.f)
                algoAnim = static_cast<float>(cur);
            algoAnim += (cur - algoAnim) * std::min(1.f, dt * 16.f);
            if (std::fabs(algoAnim - cur) < 0.001f)
                algoAnim = static_cast<float>(cur);

            const ImVec2 ha(ca.x + padIn + algoAnim * (bw + gap), ca.y + padIn);
            const ImVec2 hb(ha.x + bw, ha.y + bh);
            const ImVec4 hc = algoColorAt(algoAnim);
            glow(dl, ha, hb, hc, 11.f * s, 1.4f);
            gradRect(dl, ha, hb, withA(hc, P.dark ? 0.30f : 0.20f), withA(hc, P.dark ? 0.14f : 0.09f), 11.f * s);
            dl->AddRect(ha, hb, U32(hc, 0.85f), 11.f * s, 0, 1.3f * s);
            dl->AddLine(ImVec2(ha.x + 10.f * s, ha.y + 1.f), ImVec2(hb.x - 10.f * s, ha.y + 1.f), U32(hex(0xFFFFFF), P.dark ? 0.18f : 0.6f), 1.f);

            for (int i = 0; i < kNumAlgos; ++i)
            {
                const ImVec2 ba(ca.x + padIn + i * (bw + gap), ca.y + padIn);
                ImGui::PushID(i + 700);
                ImGui::SetCursorScreenPos(ba);
                if (ImGui::InvisibleButton("##algo", ImVec2(bw, bh)))
                {
                    selectAlgo(i);
                    commitUndo(true);
                }
                const bool hov = ImGui::IsItemHovered();
                ImGui::PopID();
                if (hov)
                {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    if (i != cur)
                        dl->AddRectFilled(ba, ImVec2(ba.x + bw, ba.y + bh), U32(P.text, 0.05f), 11.f * s);
                }
                const float sel = 1.f - std::min(1.f, std::fabs(algoAnim - i));
                const ImVec4 tc = mix(hov ? P.text : P.textDim, P.text, sel);
                const ImVec4 ic = algoColor(i);
                // icon + name, centered as a pair
                const float ir = 5.5f * s, igap = 5.f * s;
                const ImVec2 tsz = textSize(fBold, kAlgoNames[i]);
                const float px = ba.x + bw * 0.5f - (ir * 2.f + igap + tsz.x) * 0.5f;
                drawAlgoIcon(dl, i, ImVec2(px + ir, ba.y + bh * 0.5f), ir, U32(ic, 0.6f + 0.4f * std::max(sel, hov ? 1.f : 0.f)));
                text(dl, fBold, ImVec2(px + ir * 2.f + igap, ba.y + bh * 0.5f - tsz.y * 0.5f), U32(tc), kAlgoNames[i]);
            }
        }

        // ---- right side: tools row above the preset bar ----
        {
            const float blockW = 300.f * s;
            const float bx0 = W - pad - blockW, bx1 = W - pad;
            const float rowH = 20.f * s;
            const float rcy = top + rowH * 0.5f;
            const float k = 0.72f; // icon scale for the small row
            float x = bx1;

            text(dl, fSmall, ImVec2(bx0 + 2.f * s, rcy - fs(fSmall) * 0.5f - 1.f * s), U32(P.textFaint), "PRESET");

            // dark / light toggle
            const float bh = rowH;
            const ImVec2 ma(x - 28.f * s, top), mb(x, top + bh);
            ImGui::SetCursorScreenPos(ma);
            if (ImGui::InvisibleButton("##mode", mb - ma))
                setDarkMode(! darkMode);
            const bool mhov = ImGui::IsItemHovered();
            if (mhov)
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                tooltip(darkMode ? "Light mode" : "Dark mode");
            }
            iconButtonFrame(dl, ma, mb, mhov);
            const ImVec2 mc((ma.x + mb.x) * 0.5f, rcy);
            if (darkMode)
            {
                dl->AddCircleFilled(mc, 7.5f * k * s, U32(P.text), 32);
                dl->AddCircleFilled(ImVec2(mc.x + 4.f * k * s, mc.y - 3.f * k * s), 6.5f * k * s,
                                    U32(mix(P.bgTop, P.text, mhov ? 0.10f : 0.05f)), 32);
            }
            else
            {
                dl->AddCircleFilled(mc, 4.5f * k * s, U32(P.text), 24);
                for (int r = 0; r < 8; ++r)
                {
                    const float ang = r * IM_PI / 4.f;
                    dl->AddLine(ImVec2(mc.x + std::cos(ang) * 7.f * k * s, mc.y + std::sin(ang) * 7.f * k * s),
                                ImVec2(mc.x + std::cos(ang) * 10.f * k * s, mc.y + std::sin(ang) * 10.f * k * s),
                                U32(P.text), 1.4f * s);
                }
            }
            x = ma.x - 4.f * s;

            // theme selector (swatch + chevron)
            const float tw = 44.f * s;
            const ImVec2 ta(x - tw, top), tb(x, top + bh);
            ImGui::SetCursorScreenPos(ta);
            if (ImGui::InvisibleButton("##theme", tb - ta))
                ImGui::OpenPopup("##themes");
            const bool thov = ImGui::IsItemHovered();
            if (thov)
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                tooltip("Theme: %s", tr(kThemes[themeIndex].name));
            }
            iconButtonFrame(dl, ta, tb, thov);
            gradRectTheme(dl, ImVec2(ta.x + 7.f * s, rcy - 5.f * s), ImVec2(ta.x + 25.f * s, rcy + 5.f * s), 5.f * s);
            const ImVec2 cc(tb.x - 10.f * s, rcy);
            dl->AddTriangleFilled(ImVec2(cc.x - 3.5f * s, cc.y - 1.5f * s), ImVec2(cc.x + 3.5f * s, cc.y - 1.5f * s),
                                  ImVec2(cc.x, cc.y + 2.5f * s), U32(P.textDim));
            ImGui::SetNextWindowPos(ImVec2(bx1, top + bh + 6.f * s), ImGuiCond_Always, ImVec2(1.f, 0.f));
            drawThemePopup();
            x = ta.x - 10.f * s;

            // redo, undo
            for (int i = 0; i < 2; ++i)
            {
                const bool isRedo = i == 0;
                const ImVec2 ua(x - 28.f * s, top), ub(x, top + bh);
                const bool enabled = isRedo ? ! redoStack.empty() : ! undoStack.empty();
                ImGui::PushID(i + 900);
                ImGui::SetCursorScreenPos(ua);
                const bool clicked = ImGui::InvisibleButton("##undo", ub - ua);
                const bool hov = ImGui::IsItemHovered() && enabled;
                ImGui::PopID();
                if (clicked && enabled)
                    isRedo ? redo() : undo();
                if (hov)
                {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    tooltip(isRedo ? "Redo (Ctrl+Shift+Z)" : "Undo (Ctrl+Z)");
                }
                iconButtonFrame(dl, ua, ub, hov, enabled);
                drawUndoIcon(dl, (ua + ub) * 0.5f, isRedo, U32(enabled ? (hov ? P.text : P.textDim) : P.textFaint), k);
                x = ua.x - 4.f * s;
            }

            // language: English and Spanish flags, the active one lit
            x -= 6.f * s;
            for (int lang = kNumLangs - 1; lang >= 0; --lang)
            {
                const float fw = 26.f * s;
                const ImVec2 la(x - fw, top), lb(x, top + bh);
                ImGui::PushID(lang + 950);
                ImGui::SetCursorScreenPos(la);
                const bool clicked = ImGui::InvisibleButton("##lang", lb - la);
                const bool hov = ImGui::IsItemHovered();
                ImGui::PopID();
                const bool active = uiLang() == lang;
                if (clicked && ! active)
                {
                    uiLang() = lang;
                    persistPrefs();
                }
                if (hov)
                {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    if (tooltipDelayPassed("lang")) ImGui::SetTooltip("%s", lang == kLangEs ? "Espa\xc3\xb1ol" : "English"); // each in its own language
                }
                const ImVec2 fa(la.x + 3.f * s, rcy - 7.f * s), fb(lb.x - 3.f * s, rcy + 7.f * s);
                drawFlag(dl, lang, fa, fb, active ? 1.f : (hov ? 0.75f : 0.4f));
                if (active)
                    dl->AddRect(ImVec2(fa.x - 2.f * s, fa.y - 2.f * s), ImVec2(fb.x + 2.f * s, fb.y + 2.f * s), U32(P.text, 0.9f), 3.f * s, 0, 1.2f * s);
                x = la.x - 2.f * s;
            }

            // preset bar spanning the block
            drawPresetBar(dl, ImVec2(bx0, top + rowH + 3.f * s), 29.f * s, blockW);
        }
    }

    // [<] [ preset name v ] [>] [save] [dice]
    void drawPresetBar(ImDrawList* dl, ImVec2 a, float h, float width)
    {
        const float arrowW = 22.f * s, gap = 4.f * s;
        const float nameW = width - arrowW * 2.f - gap * 3.f - 4.f * s - h * 2.f;
        const float barRight = a.x + width;
        float x = a.x;
        const float cy = a.y + h * 0.5f;

        auto arrow = [&](const char* id, bool left) {
            const ImVec2 ba(x, a.y), bb(x + arrowW, a.y + h);
            ImGui::SetCursorScreenPos(ba);
            const bool clicked = ImGui::InvisibleButton(id, bb - ba);
            const bool hov = ImGui::IsItemHovered();
            if (hov) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            iconButtonFrame(dl, ba, bb, hov);
            const ImVec2 c = (ba + bb) * 0.5f;
            const float d = left ? -1.f : 1.f;
            dl->AddTriangleFilled(ImVec2(c.x + d * 3.5f * s, c.y), ImVec2(c.x - d * 2.5f * s, c.y - 4.5f * s),
                                  ImVec2(c.x - d * 2.5f * s, c.y + 4.5f * s), U32(hov ? P.text : P.textDim));
            x += arrowW + gap;
            return clicked;
        };

        const int n = static_cast<int>(presets.size());
        if (arrow("##prevpreset", true) && n > 0)
            loadPreset(currentPreset < 0 ? 0 : (currentPreset + n - 1) % n);

        // name box (opens the preset browser dropdown)
        {
            const ImVec2 na(x, a.y), nb(x + nameW, a.y + h);
            ImGui::SetCursorScreenPos(na);
            const bool popupOpen = ImGui::IsPopupOpen("##presetbrowser");
            if (ImGui::InvisibleButton("##presetname", nb - na))
            {
                presetBrowserOpening = true;
                ImGui::OpenPopup("##presetbrowser");
            }
            const bool hov = ImGui::IsItemHovered();
            if (hov)
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                tooltip(popupOpen ? "Close the preset browser" : "Browse presets");
            }
            inset(dl, na, nb, 9.f * s);
            if (hov || popupOpen)
                dl->AddRect(na, nb, U32(P.a, 0.5f), 9.f * s, 0, 1.f);
            std::string label = currentName;
            const bool modified = presetModified();
            // icon of the current algorithm
            const int curAlgo = algoFromParams(pv);
            drawAlgoIcon(dl, curAlgo, ImVec2(na.x + 16.f * s, cy), 6.f * s, U32(algoColor(curAlgo)));
            // ellipsize to fit
            const float maxW = nameW - 52.f * s;
            while (label.size() > 3 && textSize(fBold, (label + (modified ? " *" : "")).c_str()).x > maxW)
                label = label.substr(0, label.size() - 4) + "...";
            if (modified)
                label += " *";
            text(dl, fBold, ImVec2(na.x + 28.f * s, cy - fs(fBold) * 0.5f - 1.f * s), U32(P.text), label.c_str());
            // chevron (dropdown)
            {
                const ImVec2 cc(nb.x - 12.f * s, cy);
                const float ang = popupOpen ? IM_PI : 0.f;
                const float ca = std::cos(ang), sa = std::sin(ang);
                auto R = [&](float px, float py) { return ImVec2(cc.x + px * ca - py * sa, cc.y + px * sa + py * ca); };
                dl->AddTriangleFilled(R(0.f, 3.f * s), R(-4.f * s, -2.f * s), R(4.f * s, -2.f * s),
                                      U32(popupOpen ? P.b : P.textDim));
            }

            // The v0.1 browser artwork, drawn as a fixed overlay instead of growing the host window.
            const float winW = static_cast<float>(getWidth());
            const float winH = static_cast<float>(getHeight());
            const float popupW = std::min(winW, std::round(kSideW * s));
            const ImVec2 popupPos(winW - popupW, 0.f);
            ImGui::SetNextWindowPos(popupPos, ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(popupW, winH), ImGuiCond_Always);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
            const ImGuiWindowFlags popupFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
                                              | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground
                                              | ImGuiWindowFlags_NoScrollWithMouse;
            if (ImGui::BeginPopup("##presetbrowser", popupFlags))
            {
                // Keep the popup itself hovered so the opening click cannot close it; only its widgets are inert.
                if (presetBrowserOpening)
                    ImGui::BeginDisabled();
                drawPresetBrowser(popupPos, ImVec2(popupW, winH));
                if (presetBrowserOpening)
                    ImGui::EndDisabled();
                ImGui::EndPopup();
            }
            presetBrowserOpening = false;
            ImGui::PopStyleVar(2);

            x += nameW + gap;
        }

        if (arrow("##nextpreset", false) && n > 0)
            loadPreset(currentPreset < 0 ? 0 : (currentPreset + 1) % n);

        // save
        {
            x += 4.f * s;
            const ImVec2 sa(x, a.y), sb(x + h, a.y + h);
            ImGui::SetCursorScreenPos(sa);
            if (ImGui::InvisibleButton("##savepreset", sb - sa))
            {
                const bool curUser = currentPreset < 0 || currentPreset >= static_cast<int>(presets.size())
                                   || ! presets[currentPreset].path.empty();
                std::snprintf(saveName, sizeof(saveName), "%s", curUser ? currentName.c_str() : "");
                // re-saving a user preset keeps its author; otherwise the last author used
                const bool user = currentPreset >= 0 && currentPreset < static_cast<int>(presets.size())
                                && ! presets[currentPreset].path.empty();
                std::snprintf(saveAuthor, sizeof(saveAuthor), "%s",
                              user && ! presets[currentPreset].author.empty() ? presets[currentPreset].author.c_str()
                                                                             : authorName.c_str());
                // the category of whatever was loaded is a good guess for its variation
                const bool any = currentPreset >= 0 && currentPreset < static_cast<int>(presets.size());
                std::snprintf(saveCategory, sizeof(saveCategory), "%s", any ? presets[currentPreset].category.c_str() : "");
                saveFocus = true;
                ImGui::OpenPopup("##savepopup");
            }
            const bool hov = ImGui::IsItemHovered();
            if (hov)
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                tooltip("Save preset");
            }
            iconButtonFrame(dl, sa, sb, hov);
            // floppy disk
            const ImVec2 c = (sa + sb) * 0.5f;
            const float r = 7.f * s;
            const ImU32 col = U32(hov ? P.text : P.textDim);
            dl->AddRect(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), col, 2.f * s, 0, 1.5f * s);
            dl->AddRectFilled(ImVec2(c.x - r * 0.5f, c.y - r), ImVec2(c.x + r * 0.45f, c.y - r * 0.3f), col, 1.f * s);
            dl->AddRectFilled(ImVec2(c.x - r * 0.55f, c.y + r * 0.15f), ImVec2(c.x + r * 0.55f, c.y + r), col, 1.f * s);
            ImGui::SetNextWindowPos(ImVec2(barRight, sb.y + 6.f * s), ImGuiCond_Always, ImVec2(1.f, 0.f));
            drawSavePopup();
            x += h + gap;
        }

        // dice: randomize everything (except fill mode, limiter and dry/wet)
        if (dice(dl, "globaldice", ImVec2(x + h * 0.5f, cy), h))
            randomize(kDiceAll);
    }

    // ---- preset browser helpers ----

    static std::string lowerCase(std::string v)
    {
        for (char& c : v) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return v;
    }

    // every word of the search has to appear in the name, author or category
    bool presetMatches(const PresetEntry& pe, const std::string& query) const
    {
        const std::string hay = lowerCase(pe.name + " " + pe.author + " " + pe.category);
        size_t pos = 0;
        while (pos < query.size())
        {
            while (pos < query.size() && query[pos] == ' ') ++pos;
            const size_t end = std::min(query.find(' ', pos), query.size());
            if (end > pos && hay.find(query.substr(pos, end - pos)) == std::string::npos)
                return false;
            pos = end;
        }
        return true;
    }

    // clip a string to a pixel width with "..."
    std::string fitText(ImFont* f, std::string t, float maxW) const
    {
        t = tr(t.c_str());
        if (textSize(f, t.c_str()).x <= maxW)
            return t;
        while (t.size() > 1 && textSize(f, (t + "...").c_str()).x > maxW)
            t.pop_back();
        return t + "...";
    }

    // five-pointed star (filled or outlined)
    void drawStar(ImDrawList* dl, ImVec2 c, float r, ImU32 col, bool filled)
    {
        ImVec2 pts[10];
        for (int k = 0; k < 10; ++k)
        {
            const float ang = -IM_PI * 0.5f + k * IM_PI / 5.f;
            const float rr = (k & 1) ? r * 0.45f : r;
            pts[k] = ImVec2(c.x + std::cos(ang) * rr, c.y + std::sin(ang) * rr);
        }
        if (filled)
            for (int k = 0; k < 10; ++k)
                dl->AddTriangleFilled(c, pts[k], pts[(k + 1) % 10], col);
        else
            dl->AddPolyline(pts, 10, col, ImDrawFlags_Closed, std::max(1.f, 1.2f * s));
    }

    void drawTrash(ImDrawList* dl, ImVec2 c, float r, ImU32 col)
    {
        const float th = std::max(1.f, 1.3f * s);
        dl->AddLine(ImVec2(c.x - r, c.y - r * 0.7f), ImVec2(c.x + r, c.y - r * 0.7f), col, th);           // lid
        dl->AddLine(ImVec2(c.x - r * 0.3f, c.y - r), ImVec2(c.x + r * 0.3f, c.y - r), col, th);           // handle
        dl->AddRect(ImVec2(c.x - r * 0.7f, c.y - r * 0.5f), ImVec2(c.x + r * 0.7f, c.y + r), col, 1.5f * s, 0, th);
        dl->AddLine(ImVec2(c.x, c.y - r * 0.2f), ImVec2(c.x, c.y + r * 0.7f), col, th);
    }

    // The browser used to be a right-hand sidebar. This is the same panel, drawn inside the popup so the host
    // window keeps its size; every interaction still happens through ImGui widgets in the popup window.
    void drawPresetBrowser(ImVec2 winPos, ImVec2 winSize)
    {
        const float pad = 16.f * s;
        const ImVec2 a(winPos.x, winPos.y + pad);
        const ImVec2 b(winPos.x + winSize.x - pad, winPos.y + winSize.y - pad);
        if (b.x - a.x < 180.f * s || b.y - a.y < 220.f * s)
            return;

        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float top = panel(dl, a, b, "PRESETS");

        // close button
        {
            const float bs = 22.f * s;
            const ImVec2 ca(b.x - 12.f * s - bs, a.y + 10.f * s), cb(ca.x + bs, ca.y + bs);
            ImGui::SetCursorScreenPos(ca);
            if (ImGui::InvisibleButton("##presetbrowseclose", cb - ca))
                ImGui::CloseCurrentPopup();
            const bool hov = ImGui::IsItemHovered();
            if (hov)
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                tooltip("Close");
            }
            iconButtonFrame(dl, ca, cb, hov);
            dl_x(dl, (ca + cb) * 0.5f, 4.f * s, U32(hov ? P.text : P.textDim));
        }

        const float x = a.x + 14.f * s, xr = b.x - 14.f * s;
        float y = top - 6.f * s;

        // favourites filter + search
        float sx = x;
        {
            const float sh = 28.f * s;
            const ImVec2 fa(x, y), fb(x + sh, y + sh);
            ImGui::SetCursorScreenPos(fa);
            if (ImGui::InvisibleButton("##browsefavonly", fb - fa))
                favOnly = ! favOnly;
            const bool hv = ImGui::IsItemHovered();
            if (hv)
            {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                tooltip(favOnly ? "Showing favourites only: click to show all presets" : "Show favourites only");
            }
            if (favOnly)
                dl->AddRectFilled(fa, fb, U32(P.c, 0.22f), sh * 0.5f);
            iconButtonFrame(dl, fa, fb, hv);
            drawStar(dl, (fa + fb) * 0.5f, 7.f * s, U32(favOnly ? P.c : (hv ? P.text : P.textDim)), favOnly);
            sx = fb.x + 6.f * s;
        }
        {
            const float sh = 28.f * s;
            const float x = sx;
            ImGui::SetCursorScreenPos(ImVec2(x, y));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(28.f * s, (sh - fs(fBody)) * 0.5f));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, sh * 0.5f);
            ImGui::PushItemWidth(xr - x);
            ImGui::InputTextWithHint("##presetsearch", tr("Search name, author, category"), presetSearch, sizeof(presetSearch));
            ImGui::PopItemWidth();
            ImGui::PopStyleVar(2);
            const ImVec2 mc(x + 14.f * s, y + sh * 0.5f - 1.f * s);
            dl->AddCircle(mc, 5.f * s, U32(P.textDim), 16, 1.5f * s);
            dl->AddLine(ImVec2(mc.x + 3.6f * s, mc.y + 3.6f * s), ImVec2(mc.x + 7.f * s, mc.y + 7.f * s), U32(P.textDim), 1.6f * s);
            if (presetSearch[0] != '\0')
            {
                const ImVec2 cc(xr - 14.f * s, y + sh * 0.5f);
                ImGui::SetCursorScreenPos(ImVec2(cc.x - 10.f * s, cc.y - 10.f * s));
                if (ImGui::InvisibleButton("##presetclearsearch", ImVec2(20.f * s, 20.f * s)))
                    presetSearch[0] = '\0';
                dl_x(dl, cc, 3.5f * s, U32(ImGui::IsItemHovered() ? P.text : P.textDim));
            }
            y += sh + 10.f * s;
        }

        // filtered, then sorted rows
        const std::string query = lowerCase(presetSearch);
        std::vector<int> rows;
        for (int i = 0; i < static_cast<int>(presets.size()); ++i)
        {
            const PresetEntry& pe = presets[static_cast<size_t>(i)];
            if ((! favOnly || isFavourite(pe)) && (query.empty() || presetMatches(pe, query)))
                rows.push_back(i);
        }
        if (presetSortCol >= 0)
        {
            const int col = presetSortCol;
            const bool desc = presetSortDesc;
            std::stable_sort(rows.begin(), rows.end(), [&](int ia, int ib) {
                const PresetEntry& pa = presets[static_cast<size_t>(ia)];
                const PresetEntry& pb = presets[static_cast<size_t>(ib)];
                const std::string& fa = col == 0 ? pa.name : (col == 1 ? pa.author : pa.category);
                const std::string& fb = col == 0 ? pb.name : (col == 1 ? pb.author : pb.category);
                if (fa.empty() != fb.empty()) return fb.empty();
                const std::string la = lowerCase(fa), lb = lowerCase(fb);
                if (la == lb) return lowerCase(pa.name) < lowerCase(pb.name);
                return desc ? la > lb : la < lb;
            });
        }

        // sortable column headers
        const float colW = xr - x;
        const float cx[3] = { x, x + colW * 0.50f, x + colW * 0.75f };
        const float cw[3] = { colW * 0.50f, colW * 0.25f, colW * 0.25f };
        {
            static const char* const heads[3] = { "NAME", "AUTHOR", "CATEGORY" };
            const float hh = 20.f * s;
            for (int c = 0; c < 3; ++c)
            {
                const ImVec2 ha(cx[c], y), hb(cx[c] + cw[c] - 4.f * s, y + hh);
                ImGui::SetCursorScreenPos(ha);
                ImGui::PushID(c + 400);
                if (ImGui::InvisibleButton("##presethead", hb - ha))
                {
                    if (presetSortCol != c) { presetSortCol = c; presetSortDesc = false; }
                    else if (! presetSortDesc) presetSortDesc = true;
                    else presetSortCol = -1;
                }
                const bool hv = ImGui::IsItemHovered();
                ImGui::PopID();
                if (hv)
                {
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    dl->AddRectFilled(ha, hb, U32(P.text, 0.05f), 5.f * s);
                    tooltip("Sort by %s", tr(c == 0 ? "name" : (c == 1 ? "author" : "category")));
                }
                const bool sorted = presetSortCol == c;
                const float tx = ha.x + (c == 0 ? 56.f * s : 4.f * s);
                text(dl, fSmall, ImVec2(tx, ha.y + (hh - fs(fSmall)) * 0.5f - 0.5f * s),
                     U32(sorted ? P.text : (hv ? P.textDim : P.textFaint)), heads[c]);
                if (sorted)
                {
                    const float ax = tx + textSize(fSmall, heads[c]).x + 8.f * s, ay = ha.y + hh * 0.5f;
                    const float d = presetSortDesc ? 1.f : -1.f;
                    dl->AddTriangleFilled(ImVec2(ax - 3.5f * s, ay - d * 2.f * s), ImVec2(ax + 3.5f * s, ay - d * 2.f * s),
                                          ImVec2(ax, ay + d * 2.5f * s), U32(P.b));
                }
            }
            y += hh + 2.f * s;
            dl->AddLine(ImVec2(x, y), ImVec2(xr, y), U32(P.panelBorder), 1.f);
            y += 4.f * s;
        }

        // scrolling list, with the selected preset's details below it
        const float infoH = 74.f * s;
        const float listH = b.y - 12.f * s - infoH - 10.f * s - y;
        ImGui::SetCursorScreenPos(ImVec2(x - 4.f * s, y));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.f, 0.f));
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 6.f * s);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, IM_COL32(0, 0, 0, 0));
        if (ImGui::BeginChild("##presetside", ImVec2(xr - x + 8.f * s, std::max(40.f * s, listH)), false))
        {
            ImDrawList* pdl = ImGui::GetWindowDrawList();
            const float rh = 30.f * s;
            const float w = xr - x;
            int deleteIndex = -1;
            bool shownUserHeader = false;
            for (size_t r = 0; r < rows.size(); ++r)
            {
                const int i = rows[r];
                const PresetEntry& pe = presets[static_cast<size_t>(i)];
                const bool isUser = ! pe.path.empty();
                if (presetSortCol < 0 && query.empty() && isUser && ! shownUserHeader)
                {
                    shownUserHeader = true;
                    const ImVec2 hp = ImGui::GetCursorScreenPos();
                    pdl->AddLine(ImVec2(hp.x + 4.f * s, hp.y + 6.f * s), ImVec2(hp.x + w, hp.y + 6.f * s), U32(P.panelBorder), 1.f);
                    ImGui::Dummy(ImVec2(w, 12.f * s));
                }
                const ImVec2 ra = ImGui::GetCursorScreenPos();
                const ImVec2 rb(ra.x + w, ra.y + rh - 2.f * s);
                ImGui::PushID(i);
                const bool armed = deleteArmed == i;
                const float delW = armed ? 64.f * s : 24.f * s;
                ImGui::SetCursorScreenPos(ImVec2(rb.x - delW, ra.y));
                if (ImGui::InvisibleButton("##del", ImVec2(delW, rh - 2.f * s)))
                {
                    if (armed) { deleteIndex = i; deleteArmed = -1; }
                    else deleteArmed = i;
                }
                const bool delHov = ImGui::IsItemHovered();
                if (delHov)
                    tooltip(armed ? "Click again to delete" : (isUser ? "Delete preset (asks to confirm)"
                                                                       : "Delete: factory presets are hidden (restore them at the bottom of the list)"));
                ImGui::SetCursorScreenPos(ImVec2(ra.x, ra.y));
                const bool favClicked = ImGui::InvisibleButton("##fav", ImVec2(24.f * s, rh - 2.f * s));
                const bool favHov = ImGui::IsItemHovered();
                if (favClicked) toggleFavourite(pe);
                if (favHov) tooltip(isFavourite(pe) ? "Remove from favourites" : "Add to favourites");
                ImGui::SetCursorScreenPos(ImVec2(ra.x + 24.f * s, ra.y));
                const bool clicked = ImGui::InvisibleButton("##row", ImVec2(w - 24.f * s - delW, rh - 2.f * s));
                const bool hov = ImGui::IsItemHovered() || delHov || favHov;
                ImGui::PopID();
                if (clicked)
                {
                    loadPreset(i); // keep the browser open so presets can be auditioned
                    deleteArmed = -1;
                }
                if (hov)
                    ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (armed && ! hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                    deleteArmed = -1;

                if (i == currentPreset)
                    pdl->AddRectFilled(ra, rb, U32(P.a, 0.16f), 7.f * s);
                else if (hov)
                    pdl->AddRectFilled(ra, rb, U32(P.text, 0.06f), 7.f * s);

                const float cy = (ra.y + rb.y) * 0.5f;
                {
                    const bool fav = isFavourite(pe);
                    if (fav || hov)
                        drawStar(pdl, ImVec2(ra.x + 12.f * s, cy), 6.f * s,
                                 U32(fav ? P.c : (favHov ? P.text : P.textFaint)), fav);
                }
                const int pa = algoFromParams(pe.values);
                const ImVec4 ac = algoColor(pa);
                const ImVec2 bc(ra.x + 34.f * s, cy);
                const float br = 9.f * s;
                pdl->AddRectFilled(ImVec2(bc.x - br, bc.y - br), ImVec2(bc.x + br, bc.y + br), U32(ac, P.dark ? 0.16f : 0.12f), 5.f * s);
                drawAlgoIcon(pdl, pa, bc, 5.f * s, U32(ac));
                const ImU32 strong = U32(i == currentPreset || hov ? P.text : P.textDim);
                const float colOff = ra.x - x;
                text(pdl, fBody, ImVec2(ra.x + 50.f * s, cy - fs(fBody) * 0.5f - 1.f * s), strong,
                     fitText(fBody, pe.name, cw[0] - 56.f * s).c_str());
                const std::string au = pe.author.empty() ? std::string("-") : pe.author;
                text(pdl, fSmall, ImVec2(cx[1] + colOff + 4.f * s, cy - fs(fSmall) * 0.5f - 0.5f * s),
                     U32(pe.author.empty() ? P.textFaint : (pe.author == kFactoryAuthor ? P.textDim : P.grad(0.5f))),
                     fitText(fSmall, au, cw[1] - 10.f * s).c_str());
                if (! pe.category.empty())
                {
                    const std::string cat = fitText(fSmall, pe.category, cw[2] - 44.f * s);
                    const float tw = textSize(fSmall, cat.c_str()).x;
                    const ImVec2 ca(cx[2] + colOff + 2.f * s, cy - 9.f * s), cb(ca.x + tw + 14.f * s, cy + 9.f * s);
                    pdl->AddRectFilled(ca, cb, U32(P.b, P.dark ? 0.14f : 0.12f), 9.f * s);
                    text(pdl, fSmall, ImVec2(ca.x + 7.f * s, cy - fs(fSmall) * 0.5f - 0.5f * s), U32(P.text, 0.85f), cat.c_str());
                }
                if (armed)
                {
                    const ImVec2 da(rb.x - delW + 2.f * s, cy - 10.f * s), db(rb.x - 2.f * s, cy + 10.f * s);
                    pdl->AddRectFilled(da, db, U32(P.rec, delHov ? 1.f : 0.85f), 10.f * s);
                    textCentered(pdl, fSmall, (da + db) * 0.5f, IM_COL32_WHITE, "delete?");
                }
                else if (hov)
                    drawTrash(pdl, ImVec2(rb.x - 12.f * s, cy), 5.f * s, U32(delHov ? P.rec : P.textDim));

                ImGui::SetCursorScreenPos(ImVec2(ra.x, ra.y + rh));
                ImGui::Dummy(ImVec2(0, 0));
            }
            if (rows.empty())
            {
                const ImVec2 hp = ImGui::GetCursorScreenPos();
                text(pdl, fSmall, ImVec2(hp.x + 8.f * s, hp.y + 10.f * s), U32(P.textFaint),
                     favOnly && query.empty() ? "No favourites yet: click the star on a preset" : "No preset matches the search");
                ImGui::Dummy(ImVec2(w, 36.f * s));
            }
            if (! hiddenFactory.empty())
            {
                char buf[64];
                std::snprintf(buf, sizeof(buf), tr("%d hidden factory preset%s \xc2\xb7 restore"), static_cast<int>(hiddenFactory.size()),
                              hiddenFactory.size() == 1 ? "" : "s");
                const ImVec2 hp = ImGui::GetCursorScreenPos();
                const ImVec2 ts = textSize(fSmall, buf);
                const ImVec2 la(hp.x + 8.f * s, hp.y + 10.f * s);
                ImGui::SetCursorScreenPos(la);
                if (ImGui::InvisibleButton("##presetrestore", ImVec2(ts.x, ts.y + 4.f * s)))
                    restoreHiddenPresets();
                const bool hv = ImGui::IsItemHovered();
                if (hv) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                text(pdl, fSmall, la, U32(hv ? P.text : P.textFaint), buf);
                ImGui::SetCursorScreenPos(ImVec2(hp.x, la.y + ts.y + 12.f * s));
                ImGui::Dummy(ImVec2(w, 0.f));
            }
            if (deleteIndex >= 0)
                deletePreset(deleteIndex);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);

        // selected preset card at the bottom
        {
            const ImVec2 ca(x, b.y - 12.f * s - infoH), cb(xr, b.y - 12.f * s);
            gradRectTheme(dl, ca, cb, 10.f * s, P.dark ? 0.13f : 0.08f);
            dl->AddRect(ca, cb, U32(P.grad(0.5f), 0.35f), 10.f * s, 0, 1.f);
            const bool valid = currentPreset >= 0 && currentPreset < static_cast<int>(presets.size());
            const PresetEntry* pe = valid ? &presets[static_cast<size_t>(currentPreset)] : nullptr;
            const int algo = algoFromParams(pv);
            const ImVec4 ac = algoColor(algo);
            const ImVec2 bc(ca.x + 24.f * s, ca.y + 24.f * s);
            dl->AddRectFilled(ImVec2(bc.x - 12.f * s, bc.y - 12.f * s), ImVec2(bc.x + 12.f * s, bc.y + 12.f * s), U32(ac, 0.18f), 6.f * s);
            drawAlgoIcon(dl, algo, bc, 7.f * s, U32(ac));
            const float tx = ca.x + 46.f * s;
            const std::string nm = currentName + (presetModified() ? " *" : "");
            text(dl, fBold, ImVec2(tx, ca.y + 10.f * s), U32(P.text), fitText(fBold, nm, cb.x - tx - 12.f * s).c_str());
            std::string line = pe != nullptr && ! pe->author.empty() ? "by " + pe->author : std::string("unknown author");
            text(dl, fSmall, ImVec2(tx, ca.y + 30.f * s), U32(P.textDim), fitText(fSmall, line, cb.x - tx - 12.f * s).c_str());
            float px = tx;
            const float py = ca.y + 48.f * s;
            if (pe != nullptr && ! pe->category.empty())
            {
                const float tw = textSize(fSmall, pe->category.c_str()).x;
                dl->AddRectFilled(ImVec2(px, py), ImVec2(px + tw + 14.f * s, py + 18.f * s), U32(P.b, 0.18f), 9.f * s);
                text(dl, fSmall, ImVec2(px + 7.f * s, py + 9.f * s - fs(fSmall) * 0.5f - 0.5f * s), U32(P.text), pe->category.c_str());
                px += tw + 22.f * s;
            }
            text(dl, fSmall, ImVec2(px, py + 9.f * s - fs(fSmall) * 0.5f - 0.5f * s), U32(ac), kAlgoNames[algo]);
            if (! valid)
                textRight(dl, fSmall, ImVec2(cb.x - 12.f * s, ca.y + 12.f * s), U32(P.textFaint), "not saved");
        }
    }

    static void dl_x(ImDrawList* dl, ImVec2 c, float r, ImU32 col)
    {
        dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), col, 1.6f);
        dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), col, 1.6f);
    }

    void drawSavePopup()
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.f * s, 12.f * s));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8.f * s, 6.f * s));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 7.f * s);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.f * s, 8.f * s));
        if (ImGui::BeginPopup("##savepopup", ImGuiWindowFlags_NoMove))
        {
            ImDrawList* pdl = ImGui::GetWindowDrawList();
            const float w = 240.f * s;
            text(pdl, fSmall, ImGui::GetCursorScreenPos(), U32(P.textDim), "SAVE PRESET AS");
            ImGui::Dummy(ImVec2(w, fs(fSmall) + 2.f * s));
            if (saveFocus)
            {
                ImGui::SetKeyboardFocusHere();
                saveFocus = false;
            }
            ImGui::PushItemWidth(w);
            bool enter = ImGui::InputText("##savename", saveName, sizeof(saveName), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::PopItemWidth();
            text(pdl, fSmall, ImGui::GetCursorScreenPos(), U32(P.textDim), "AUTHOR");
            ImGui::Dummy(ImVec2(w, fs(fSmall) + 2.f * s));
            ImGui::PushItemWidth(w);
            enter = ImGui::InputTextWithHint("##saveauthor", tr("optional"), saveAuthor, sizeof(saveAuthor),
                                             ImGuiInputTextFlags_EnterReturnsTrue) || enter;
            ImGui::PopItemWidth();
            text(pdl, fSmall, ImGui::GetCursorScreenPos(), U32(P.textDim), "CATEGORY");
            ImGui::Dummy(ImVec2(w, fs(fSmall) + 2.f * s));
            ImGui::PushItemWidth(w);
            enter = ImGui::InputTextWithHint("##savecat", tr("optional"), saveCategory, sizeof(saveCategory),
                                             ImGuiInputTextFlags_EnterReturnsTrue) || enter;
            ImGui::PopItemWidth();
            // quick picks: the categories already in use
            {
                std::vector<std::string> cats;
                for (const PresetEntry& pe : presets)
                    if (! pe.category.empty() && std::find(cats.begin(), cats.end(), pe.category) == cats.end())
                        cats.push_back(pe.category);
                std::sort(cats.begin(), cats.end());
                const ImVec2 o = ImGui::GetCursorScreenPos();
                float px = o.x, py = o.y;
                const float ph = 20.f * s;
                for (size_t k = 0; k < cats.size(); ++k)
                {
                    const float pw = textSize(fSmall, cats[k].c_str()).x + 16.f * s;
                    if (px + pw > o.x + w) { px = o.x; py += ph + 4.f * s; }
                    const ImVec2 ca(px, py), cb(px + pw, py + ph);
                    ImGui::SetCursorScreenPos(ca);
                    ImGui::PushID(static_cast<int>(k) + 300);
                    if (ImGui::InvisibleButton("##cat", cb - ca))
                        std::snprintf(saveCategory, sizeof(saveCategory), "%s", cats[k].c_str());
                    const bool hv = ImGui::IsItemHovered();
                    ImGui::PopID();
                    const bool cur = cats[k] == saveCategory;
                    pdl->AddRectFilled(ca, cb, U32(cur ? P.a : P.text, cur ? 0.25f : (hv ? 0.10f : 0.05f)), ph * 0.5f);
                    textCentered(pdl, fSmall, (ca + cb) * 0.5f, U32(cur || hv ? P.text : P.textDim), cats[k].c_str());
                    if (hv) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                    px += pw + 4.f * s;
                }
                ImGui::SetCursorScreenPos(ImVec2(o.x, cats.empty() ? o.y : py + ph + 8.f * s));
                ImGui::Dummy(ImVec2(w, 0.f));
            }

            bool exists = false;
            for (int i = 0; i < static_cast<int>(presets.size()); ++i)
                exists = exists || (! presets[i].path.empty() && presets[i].name == saveName);

            const ImVec2 ba = ImGui::GetCursorScreenPos();
            const float bw = 90.f * s, bh = 28.f * s;
            const bool valid = saveName[0] != '\0';
            if (exists)
                text(pdl, fSmall, ImVec2(ba.x, ba.y + 7.f * s), U32(P.c), "Overwrites existing");
            ImGui::SetCursorScreenPos(ImVec2(ba.x + w - bw, ba.y));
            const bool clicked = ImGui::InvisibleButton("##dosave", ImVec2(bw, bh));
            const bool hov = ImGui::IsItemHovered();
            const ImVec2 sa(ba.x + w - bw, ba.y), sb(sa.x + bw, sa.y + bh);
            if (valid)
                gradRectTheme(pdl, sa, sb, 8.f * s);
            else
                pdl->AddRectFilled(sa, sb, U32(P.track), 8.f * s);
            if (hov && valid)
                pdl->AddRect(sa, sb, U32(P.text, 0.6f), 8.f * s, 0, 1.f);
            textCentered(pdl, fBold, (sa + sb) * 0.5f, U32(valid ? P.onAccent : P.textFaint), "SAVE");
            if ((clicked || enter) && valid)
            {
                savePreset(saveName);
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(4);
    }

    void drawThemePopup()
    {
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.f * s, 8.f * s));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 12.f * s);
        if (ImGui::BeginPopup("##themes", ImGuiWindowFlags_NoMove))
        {
            ImDrawList* pdl = ImGui::GetWindowDrawList();
            const float w = 200.f * s, rh = 34.f * s;

            text(pdl, fSmall, ImGui::GetCursorScreenPos() + ImVec2(8.f * s, 2.f * s), U32(P.textDim), "THEME");
            ImGui::Dummy(ImVec2(w, 22.f * s));

            for (int i = 0; i < kNumThemes; ++i)
            {
                const ImVec2 a = ImGui::GetCursorScreenPos();
                ImGui::PushID(i);
                if (ImGui::InvisibleButton("##t", ImVec2(w, rh)))
                {
                    themeIndex = i;
                    P.build(themeIndex, darkMode);
                    applyImGuiStyle();
                    persistPrefs();
                }
                const bool hov = ImGui::IsItemHovered();
                ImGui::PopID();

                if (hov || i == themeIndex)
                    pdl->AddRectFilled(a, ImVec2(a.x + w, a.y + rh), U32(P.text, i == themeIndex ? 0.08f : 0.05f), 8.f * s);

                const ThemeDef& t = kThemes[i];
                // one dot per palette colour (at least five)
                const int dots = std::max(5, t.stripeLen);
                const float dotD = 7.f * s, dotGap = 2.f * s, pitch = dotD + dotGap;
                const float cyDot = a.y + rh * 0.5f;
                for (int k = 0; k < dots; ++k)
                {
                    const float u = t.stripeLen > 1 ? static_cast<float>(k) / (dots - 1) * (t.stripeLen - 1) : 0.f;
                    const int j = std::min(static_cast<int>(u), t.stripeLen - 1);
                    const int jn = std::min(j + 1, t.stripeLen - 1);
                    const ImVec4 col = mix(hex(t.stripes[j]), hex(t.stripes[jn]), u - static_cast<float>(j));
                    pdl->AddCircleFilled(ImVec2(a.x + 10.f * s + dotD * 0.5f + k * pitch, cyDot),
                                         dotD * 0.5f, U32(col), 10);
                }
                text(pdl, fBody, ImVec2(a.x + 10.f * s + dots * pitch + 2.f * s,
                                        a.y + rh * 0.5f - fs(fBody) * 0.5f - 1.f * s), U32(P.text), t.name);
                if (i == themeIndex)
                {
                    const ImVec2 c(a.x + w - 18.f * s, a.y + rh * 0.5f);
                    pdl->AddLine(ImVec2(c.x - 5.f * s, c.y), ImVec2(c.x - 1.5f * s, c.y + 4.f * s), U32(P.b), 2.f * s);
                    pdl->AddLine(ImVec2(c.x - 1.5f * s, c.y + 4.f * s), ImVec2(c.x + 6.f * s, c.y - 4.f * s), U32(P.b), 2.f * s);
                }
            }

            // divider + dark mode switch
            const ImVec2 d = ImGui::GetCursorScreenPos();
            pdl->AddLine(ImVec2(d.x + 6.f * s, d.y + 6.f * s), ImVec2(d.x + w - 6.f * s, d.y + 6.f * s), U32(P.panelBorder), 1.f);
            ImGui::Dummy(ImVec2(w, 12.f * s));
            const ImVec2 r = ImGui::GetCursorScreenPos();
            if (ImGui::InvisibleButton("##darkrow", ImVec2(w, rh)))
                setDarkMode(! darkMode);
            if (ImGui::IsItemHovered())
                pdl->AddRectFilled(r, ImVec2(r.x + w, r.y + rh), U32(P.text, 0.05f), 8.f * s);
            text(pdl, fBody, ImVec2(r.x + 12.f * s, r.y + rh * 0.5f - fs(fBody) * 0.5f - 1.f * s), U32(P.text), "Dark mode");
            {
                const float tw = 34.f * s, th = 19.f * s;
                const ImVec2 ta(r.x + w - tw - 10.f * s, r.y + rh * 0.5f - th * 0.5f), tb(ta.x + tw, ta.y + th);
                if (darkMode) gradRectTheme(pdl, ta, tb, th * 0.5f);
                else pdl->AddRectFilled(ta, tb, U32(P.track, 1.5f), th * 0.5f);
                const float cr = th * 0.5f - 3.f * s;
                pdl->AddCircleFilled(ImVec2(darkMode ? tb.x - th * 0.5f : ta.x + th * 0.5f, ta.y + th * 0.5f), cr,
                                     IM_COL32_WHITE, 20);
            }
            // CRT look of the visualisers
            {
                const ImVec2 cr0 = ImGui::GetCursorScreenPos();
                if (ImGui::InvisibleButton("##crtrow", ImVec2(w, rh)))
                {
                    crtEnabled = ! crtEnabled;
                    for (CrtScreen& sc : crtScreens) sc.history = false;
                    persistPrefs();
                }
                if (ImGui::IsItemHovered())
                    pdl->AddRectFilled(cr0, ImVec2(cr0.x + w, cr0.y + rh), U32(P.text, 0.05f), 8.f * s);
                text(pdl, fBody, ImVec2(cr0.x + 12.f * s, cr0.y + rh * 0.5f - fs(fBody) * 0.5f - 1.f * s), U32(P.text), "CRT screens");
                const float tw = 34.f * s, th = 19.f * s;
                const ImVec2 ta(cr0.x + w - tw - 10.f * s, cr0.y + rh * 0.5f - th * 0.5f), tb(ta.x + tw, ta.y + th);
                if (crtEnabled) gradRectTheme(pdl, ta, tb, th * 0.5f);
                else pdl->AddRectFilled(ta, tb, U32(P.track, 1.5f), th * 0.5f);
                const float cr = th * 0.5f - 3.f * s;
                pdl->AddCircleFilled(ImVec2(crtEnabled ? tb.x - th * 0.5f : ta.x + th * 0.5f, ta.y + th * 0.5f), cr,
                                     IM_COL32_WHITE, 20);
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(2);
    }

    // ---- zoom handling shared by all visualisers ----

    struct MiniButton { bool clicked = false, hovered = false; ImVec2 a, b; };

    MiniButton miniButton(const char* id, ImVec2 a, ImVec2 b)
    {
        MiniButton m;
        m.a = a; m.b = b;
        ImGui::SetCursorScreenPos(a);
        m.clicked = ImGui::InvisibleButton(id, b - a);
        m.hovered = ImGui::IsItemHovered();
        if (m.hovered)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        return m;
    }

    // "- x2.0 +" cluster in the bottom-right corner of a view: input part (call before zoomInput)
    struct ZoomButtons { MiniButton minus, plus, label; };

    ZoomButtons zoomButtons(const char* id, ImVec2 viewB, ViewZoom& z, float minT, float maxT)
    {
        ImGui::PushID(id);
        const float bh = 18.f * s, bw = 18.f * s, lw = 42.f * s;
        const float y = viewB.y - bh - 6.f * s;
        const float xr = viewB.x - 6.f * s;
        ZoomButtons zb;
        zb.plus  = miniButton("##zp", ImVec2(xr - bw, y), ImVec2(xr, y + bh));
        zb.label = miniButton("##zl", ImVec2(xr - bw - lw, y), ImVec2(xr - bw, y + bh));
        zb.minus = miniButton("##zm", ImVec2(xr - bw * 2.f - lw, y), ImVec2(xr - bw - lw, y + bh));
        if (zb.plus.clicked)  z.time = std::min(maxT, z.time * 2.f);
        if (zb.minus.clicked) z.time = std::max(minT, z.time * 0.5f);
        if (zb.label.clicked) z = ViewZoom();
        ImGui::PopID();
        return zb;
    }

    // drawing part (call after the view content so it sits on top)
    void drawZoomButtons(ImDrawList* dl, const ZoomButtons& zb, const ViewZoom& z)
    {
        const ImVec2 a = zb.minus.a, b = zb.plus.b;
        const float r = (b.y - a.y) * 0.5f;
        dl->AddRectFilled(a, b, U32(P.inset, 0.9f), r);
        dl->AddRect(a, b, U32(P.panelBorder), r, 0, 1.f);
        auto sym = [&](const MiniButton& m, bool plus) {
            const ImVec2 c = (m.a + m.b) * 0.5f;
            const ImU32 col = U32(m.hovered ? P.text : P.textDim);
            dl->AddLine(ImVec2(c.x - 4.f * s, c.y), ImVec2(c.x + 4.f * s, c.y), col, 1.5f * s);
            if (plus)
                dl->AddLine(ImVec2(c.x, c.y - 4.f * s), ImVec2(c.x, c.y + 4.f * s), col, 1.5f * s);
        };
        sym(zb.minus, false);
        sym(zb.plus, true);
        char buf[24];
        if (std::fabs(z.amp - 1.f) > 0.01f)
            std::snprintf(buf, sizeof(buf), "%.3gx|%.2gx", z.time, z.amp);
        else
            std::snprintf(buf, sizeof(buf), "%.3gx", z.time);
        const bool zoomed = std::fabs(z.time - 1.f) > 0.01f || std::fabs(z.amp - 1.f) > 0.01f;
        textCentered(dl, fSmall, (zb.label.a + zb.label.b) * 0.5f,
                     U32(zb.label.hovered ? P.text : (zoomed ? P.grad(0.6f) : P.textDim)), buf);
    }

    // wheel = time zoom, shift+wheel = amplitude zoom, drag = pan (pannable views), double-click = reset
    bool zoomInput(const char* id, ImVec2 a, ImVec2 b, ViewZoom& z, float minT, float maxT, bool pannable,
                   bool doubleClickReset = true)
    {
        ImGui::SetCursorScreenPos(a);
        ImGui::InvisibleButton(id, b - a);
        const bool hov = ImGui::IsItemHovered();
        const bool act = ImGui::IsItemActive();
        const ImGuiIO& io = ImGui::GetIO();
        const float w = std::max(1.f, b.x - a.x);

        if (doubleClickReset && hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            z = ViewZoom();
            return hov;
        }

        if (hov)
        {
            if (io.KeyShift && (io.MouseWheel != 0.f || io.MouseWheelH != 0.f))
            {
                const float wheel = io.MouseWheel != 0.f ? io.MouseWheel : io.MouseWheelH;
                z.amp = std::max(0.5f, std::min(16.f, z.amp * std::pow(1.25f, wheel)));
            }
            else if (io.MouseWheel != 0.f)
            {
                const float m = std::max(0.f, std::min(1.f, (io.MousePos.x - a.x) / w));
                const float anchor = z.offset + m / z.time;
                z.time = std::max(minT, std::min(maxT, z.time * std::pow(1.25f, io.MouseWheel)));
                if (pannable)
                    z.offset = anchor - m / z.time;
            }
        }

        if (act && pannable && io.MouseDelta.x != 0.f)
            z.offset -= io.MouseDelta.x / w / z.time;
        if (pannable)
            z.offset = std::max(0.f, std::min(std::max(0.f, 1.f - 1.f / z.time), z.offset));
        else
            z.offset = 0.f;

        if (pannable && (act || (hov && z.time > 1.001f)))
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        return hov || act;
    }

    void zoomHint(ImDrawList* dl, ImVec2 a, ImVec2 b, bool pannable, const char* custom = nullptr)
    {
        const char* hint = custom != nullptr ? custom : pannable ? "wheel: zoom  \xc2\xb7  shift+wheel: height  \xc2\xb7  drag: pan  \xc2\xb7  double-click: reset"
                                    : "wheel: zoom  \xc2\xb7  shift+wheel: height  \xc2\xb7  double-click: reset";
        const ImVec2 ts = textSize(fSmall, hint);
        const ImVec2 ha(a.x + 6.f * s, b.y - ts.y - 9.f * s);
        if (ha.x + ts.x + 12.f * s > b.x - 90.f * s)
            return; // not enough room next to the zoom buttons
        dl->AddRectFilled(ha, ImVec2(ha.x + ts.x + 12.f * s, ha.y + ts.y + 4.f * s), U32(P.inset, 0.85f), 6.f * s);
        text(dl, fSmall, ImVec2(ha.x + 6.f * s, ha.y + 2.f * s), U32(P.textDim), hint);
    }

    // small toggle pill used for the envelope lanes; returns its width
    float envPill(ImDrawList* dl, const MiniButton& m, const char* label, const ImVec4& col, bool on)
    {
        const float r = (m.b.y - m.a.y) * 0.5f;
        dl->AddRectFilled(m.a, m.b, U32(P.inset, 0.9f), r);
        dl->AddRect(m.a, m.b, on ? U32(col, 0.6f) : U32(P.panelBorder), r, 0, 1.f);
        dl->AddCircleFilled(ImVec2(m.a.x + 9.f * s, (m.a.y + m.b.y) * 0.5f), 3.f * s, on ? U32(col) : U32(P.textFaint), 12);
        text(dl, fSmall, ImVec2(m.a.x + 16.f * s, m.a.y + (m.b.y - m.a.y - fs(fSmall)) * 0.5f - 0.5f * s),
             U32(on ? P.text : (m.hovered ? P.textDim : P.textFaint)), label);
        return m.b.x - m.a.x;
    }

    float pillWidth(const char* label) const { return textSize(fSmall, label).x + 24.f * s; }

    // ---- capture buffer visualiser ----
    void drawBufferView(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        const float top = panel(dl, a, b, "CAPTURE BUFFER");
        const ImVec2 ia(a.x + 14.f * s, top), ib(b.x - 14.f * s, b.y - 14.f * s);
        inset(dl, ia, ib, 10.f * s);
        crtAdd(ia, ib, 10.f * s);

        if (vis == nullptr)
        {
            textCentered(dl, fBody, (ia + ib) * 0.5f, U32(P.textDim), "Visualisation unavailable in this host");
            return;
        }

        const float rec = vis->recPos.load(std::memory_order_relaxed);
        const float play = vis->playPos.load(std::memory_order_relaxed);
        const float cutEnd = vis->cutEnd.load(std::memory_order_relaxed);
        const float dutyEnd = vis->dutyEnd.load(std::memory_order_relaxed);
        const float cutStart = vis->cutStart.load(std::memory_order_relaxed);
        const int rep = vis->cutRepeat.load(std::memory_order_relaxed);
        const int nIn = vis->cutsInBlock.load(std::memory_order_relaxed);
        const int curCut = vis->currentCut.load(std::memory_order_relaxed);
        const bool active = play >= 0.f && nIn > 0;
        const bool frozen = vis->frozen.load(std::memory_order_relaxed);
        const int nFreeze = frozen ? vis->freezeRegionCount.load(std::memory_order_acquire) : 0;

        // info chips
        {
            char buf[48];
            float x = b.x - 16.f * s;
            const float y = a.y + 12.f * s;
            if (frozen)
                chip(dl, ImVec2(x, y), "FROZEN", P.b, x);
            if (active)
            {
                const bool gateNow = algoFromParams(pv) == kAlgoGate;
                std::snprintf(buf, sizeof(buf), tr(gateNow ? "STEP %d / %d" : "REPEAT %d / %d"), rep + 1, nIn);
                chip(dl, ImVec2(x, y), buf, P.b, x);
                if (curCut >= 0 && curCut < phrase.numCuts && std::fabs(phrase.cuts[curCut].cents) > 1.f)
                {
                    std::snprintf(buf, sizeof(buf), "%+.1f st", phrase.cuts[curCut].cents / 100.f);
                    chip(dl, ImVec2(x, y), buf, P.c, x);
                }
            }
            else
            {
                chip(dl, ImVec2(x, y), "IDLE", P.textDim, x);
            }
        }

        // ---- input: envelope toggle, zoom buttons, then the view itself ----
        const MiniButton envBtn = miniButton("##bufenv", ImVec2(ia.x + 6.f * s, ia.y + 6.f * s),
                                             ImVec2(ia.x + 6.f * s + pillWidth("ENVELOPE"), ia.y + 24.f * s));
        if (envBtn.clicked)
            showEnv[0] = ! showEnv[0];
        const ZoomButtons zb = zoomButtons("bufzoom", ib, zBuf, 1.f, 64.f);
        const bool viewHot = zoomInput("##bufview", ia, ib, zBuf, 1.f, 64.f, true);

        const float pad = 8.f * s;
        const float x0 = ia.x + pad, x1 = ib.x - pad;
        const float w = x1 - x0;
        const float midY = (ia.y + ib.y) * 0.5f;
        const float hh = (ib.y - ia.y) * 0.5f - pad - 6.f * s;
        const float off = zBuf.offset, zt = zBuf.time;
        auto X = [&](float t) { return x0 + (t - off) * zt * w; };

        dl->PushClipRect(ImVec2(ia.x + 1.f, ia.y), ImVec2(ib.x - 1.f, ib.y), true);

        // cut region
        if (active)
        {
            const float ce = X(cutEnd), de = X(dutyEnd), cs = X(cutStart);
            gradRectTheme(dl, ImVec2(cs, ia.y + 4.f * s), ImVec2(std::max(cs + 1.f, de), ib.y - 4.f * s),
                          6.f * s, 0.10f);
            if (ce > de + 1.f)
            {
                // duty-cycle "off" part: hatched
                dl->PushClipRect(ImVec2(std::max(de, ia.x), ia.y), ImVec2(std::min(ce, ib.x), ib.y), true);
                for (float hx = de - (ib.y - ia.y); hx < ce; hx += 7.f * s)
                    dl->AddLine(ImVec2(hx, ib.y), ImVec2(hx + (ib.y - ia.y), ia.y), U32(P.textDim, 0.12f), 1.f);
                dl->PopClipRect();
            }
            dl->AddLine(ImVec2(ce, ia.y + 4.f * s), ImVec2(ce, ib.y - 4.f * s), U32(P.b, 0.45f), 1.f);
        }

        // center line
        dl->AddLine(ImVec2(x0, midY), ImVec2(x1, midY), U32(P.textFaint, 0.5f), 1.f);

        // waveform (L up, R down) over the visible part of the buffer
        {
            const int B = LiveCutVis::kBufferBins;
            const float binStart = off * B;
            const float binCount = B / zt;
            const float colW = std::max(2.f, 3.f * s);
            const int ncols = std::max(1, std::min(static_cast<int>(w / colW), static_cast<int>(binCount)));
            const float cw = w / ncols;
            for (int c = 0; c < ncols; ++c)
            {
                const int b0 = static_cast<int>(binStart + c * binCount / ncols);
                const int b1 = std::max(b0 + 1, static_cast<int>(binStart + (c + 1) * binCount / ncols));
                float pl = 0.f, pr = 0.f;
                for (int k = b0; k < b1 && k < B; ++k)
                {
                    pl = std::max(pl, vis->bufferPeakL[k]);
                    pr = std::max(pr, vis->bufferPeakR[k]);
                }
                const float t = (b0 + 0.5f) / B;
                const float x = x0 + c * cw;
                const float hl = std::max(1.f * s, std::pow(std::min(1.f, pl * zBuf.amp), 0.65f) * hh);
                const float hr = std::max(1.f * s, std::pow(std::min(1.f, pr * zBuf.amp), 0.65f) * hh);
                ImVec4 colr = P.grad(t);
                float al;
                if (frozen && nFreeze > 0)
                {
                    // Frozen: colour each waveform column by the chopped slice it belongs to, and
                    // dim the duty-cycle gaps. The same regions drive the scope and phrase map.
                    int ri = 0;
                    while (ri < nFreeze && t >= vis->freezeRegions[ri].end)
                        ++ri;
                    if (ri < nFreeze)
                    {
                        const LiveCutVis::FreezeRegion& reg = vis->freezeRegions[ri];
                        colr = P.blockColor(reg.color);
                        const bool silent = t > reg.dutyEnd;
                        const bool played = t >= reg.start && t <= play;
                        al = silent ? 0.22f : (played ? 1.f : 0.72f);
                    }
                    else
                        al = 0.2f;
                }
                else
                {
                    const bool inCut = active && t >= cutStart && t <= dutyEnd;
                    const bool played = active && t >= cutStart && t <= play;
                    al = ! active ? 0.35f : (played ? 1.f : (inCut ? 0.75f : 0.35f));
                }
                const float gapPx = cw > 3.f * s ? 1.f * s : 0.5f * s;
                dl->AddRectFilled(ImVec2(x, midY - hl), ImVec2(x + cw - gapPx, midY - 0.5f * s), U32(colr, al), 1.f * s);
                dl->AddRectFilled(ImVec2(x, midY + 0.5f * s), ImVec2(x + cw - gapPx, midY + hr), U32(colr, al * 0.8f), 1.f * s);
            }
        }

        // frozen loop: draw every chop boundary and hatch the silent part of each slice
        if (frozen && nFreeze > 0)
        {
            for (int r = 0; r < nFreeze; ++r)
            {
                const LiveCutVis::FreezeRegion& reg = vis->freezeRegions[r];
                const float rs = X(reg.start), re = X(reg.end), rd = X(reg.dutyEnd);
                const ImVec4 bc = P.blockColor(reg.color);
                dl->AddLine(ImVec2(rs, ia.y + 4.f * s), ImVec2(rs, ib.y - 4.f * s), U32(bc, 0.7f), 1.f);
                if (re > rd + 1.f)
                {
                    dl->PushClipRect(ImVec2(std::max(rd, ia.x), ia.y), ImVec2(std::min(re, ib.x), ib.y), true);
                    for (float hx = rd - (ib.y - ia.y); hx < re; hx += 7.f * s)
                        dl->AddLine(ImVec2(hx, ib.y), ImVec2(hx + (ib.y - ia.y), ia.y), U32(bc, 0.16f), 1.f);
                    dl->PopClipRect();
                }
            }
        }

        if (active)
        {
            // envelope of the current cut: amp x fade-in/out, zero during the duty-cycle gap
            if (showEnv[0] && dutyEnd > cutStart)
            {
                const float amp = vis->cutAmp.load(std::memory_order_relaxed);
                const float F = std::max(1e-4f, vis->fadeFrac.load(std::memory_order_relaxed));
                const float ey0 = ib.y - pad, ey1 = ia.y + pad + 26.f * s; // 0 .. 1
                ImVec2 pts[260];
                int n = 0;
                const int steps = 256;
                for (int k = 0; k <= steps && n < 256; ++k)
                {
                    // denser sampling near the edges where the fades are
                    const float lin = k / float(steps);
                    const float u = 0.5f - 0.5f * std::cos(lin * IM_PI);
                    const float e = amp * (1.f - std::exp(-5.f * u / F)) * (1.f - std::exp(5.f * (u - 1.f) / F));
                    pts[n++] = ImVec2(X(cutStart + u * (dutyEnd - cutStart)), ey0 + (ey1 - ey0) * std::max(0.f, std::min(1.f, e)));
                }
                pts[n++] = ImVec2(X(cutEnd), ey0);
                dl->AddPolyline(pts, n, U32(P.shadow), 0, 4.f * s);
                dl->AddPolyline(pts, n, U32(P.text, 0.9f), 0, 1.6f * s);
                dl->AddCircleFilled(pts[0], 2.5f * s, U32(P.text), 10);
            }

            // record head
            if (rec < 1.f)
            {
                const float rx = X(rec);
                dl->AddRectFilled(ImVec2(rx, ia.y), ImVec2(ib.x, ib.y), U32(P.inset, 0.5f));
                dl->AddLine(ImVec2(rx, ia.y + 4.f * s), ImVec2(rx, ib.y - 4.f * s), U32(P.rec), 1.5f * s);
                const char* lbl = "REC";
                const ImVec2 ls = textSize(fSmall, lbl);
                const ImVec2 la(rx + 4.f * s, ia.y + 6.f * s);
                dl->AddRectFilled(la, ImVec2(la.x + ls.x + 10.f * s, la.y + ls.y + 4.f * s), U32(P.rec, 0.9f), 4.f * s);
                text(dl, fSmall, ImVec2(la.x + 5.f * s, la.y + 2.f * s), IM_COL32_WHITE, lbl);
            }

            // play head
            const float px = X(play);
            for (int g = 3; g >= 1; --g)
                dl->AddLine(ImVec2(px, ia.y + 4.f * s), ImVec2(px, ib.y - 4.f * s), U32(P.b, 0.08f), g * 4.f * s);
            dl->AddLine(ImVec2(px, ia.y + 4.f * s), ImVec2(px, ib.y - 4.f * s), U32(P.text), 1.5f * s);
            dl->AddTriangleFilled(ImVec2(px - 5.f * s, ib.y - 4.f * s), ImVec2(px + 5.f * s, ib.y - 4.f * s),
                                  ImVec2(px, ib.y - 10.f * s), U32(P.text));
        }
        else
        {
            const bool playing = vis->playing.load(std::memory_order_relaxed);
            textCentered(dl, fBody, ImVec2((ia.x + ib.x) * 0.5f, midY), U32(P.textDim),
                         playing ? "Waiting for the next bar..." : "Start host playback to begin slicing");
        }

        // overview strip when zoomed: where the view sits inside the buffer
        if (zt > 1.001f)
        {
            const float sy = ia.y + 2.f * s;
            dl->AddRectFilled(ImVec2(x0, sy), ImVec2(x1, sy + 3.f * s), U32(P.track), 1.5f * s);
            dl->AddRectFilled(ImVec2(x0 + off * w, sy), ImVec2(x0 + (off + 1.f / zt) * w, sy + 3.f * s), U32(P.b, 0.8f), 1.5f * s);
        }

        dl->PopClipRect();

        envPill(dl, envBtn, "ENVELOPE", P.text, showEnv[0]);
        if (viewHot)
            zoomHint(dl, ia, ib, true);
        drawZoomButtons(dl, zb, zBuf);
    }

    // ---- live cuts visualiser ----
    void drawCutsView(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        const float top = panel(dl, a, b, "LIVE CUTS");
        const ImVec2 ia(a.x + 14.f * s, top), ib(b.x - 14.f * s, b.y - 14.f * s);

        if (vis == nullptr)
        {
            inset(dl, ia, ib, 10.f * s);
            textCentered(dl, fBody, (ia + ib) * 0.5f, U32(P.textDim), "Visualisation unavailable in this host");
            return;
        }

        LiveCutVis::Phrase tmp, prevTmp;
        if (vis->readPhrase(tmp, &prevTmp))
        {
            phrase = tmp;
            prevPhrase = prevTmp;
        }

        const int curBlock = vis->currentBlock.load(std::memory_order_relaxed);
        const int curCut = vis->currentCut.load(std::memory_order_relaxed);
        const float unitPos = vis->unitPos.load(std::memory_order_relaxed);
        const int total = std::max(1, phrase.totalUnits);
        const int subdiv = std::max(1, phrase.subdiv);
        const bool fillMode = vis->fillMode.load(std::memory_order_relaxed);
        const bool fillActive = vis->fillActive.load(std::memory_order_relaxed);
        const int barInCycle = vis->barInCycle.load(std::memory_order_relaxed);
        const int cycleBars = std::max(1, vis->cycleBars.load(std::memory_order_relaxed));
        const int fillBars = vis->fillBars.load(std::memory_order_relaxed);
        const bool dryNow = fillMode && ! fillActive;
        const bool frozen = vis->frozen.load(std::memory_order_relaxed);

        // chips
        {
            char buf[48];
            float x = b.x - 16.f * s;
            const float y = a.y + 12.f * s;
            if (fillMode)
            {
                if (fillActive)
                    std::snprintf(buf, sizeof(buf), tr("FILL %d / %d"), barInCycle - (cycleBars - fillBars) + 1, fillBars);
                else
                    std::snprintf(buf, sizeof(buf), trn("FILL IN %d BAR%s", cycleBars - fillBars - barInCycle), cycleBars - fillBars - barInCycle,
                                  cycleBars - fillBars - barInCycle == 1 ? "" : "S");
                chip(dl, ImVec2(x, y), buf, fillActive ? P.c : P.textDim, x);
            }
            if (pv[LVC_SLICER] <= 0.5f)
                chip(dl, ImVec2(x, y), "SLICER OFF", P.rec, x);
            if (algoFromParams(pv) == kAlgoGate)
                chip(dl, ImVec2(x, y), pv[LVC_GATEMODE] > 0.5f ? "GATE PATTERN" : "GATE RANDOM", algoColor(kAlgoGate), x);
            std::snprintf(buf, sizeof(buf), trn("%d BAR PHRASE", std::max(0, phrase.totalUnits / subdiv)), std::max(0, phrase.totalUnits / subdiv));
            chip(dl, ImVec2(x, y), buf, P.a, x);
            const bool playing = vis->playing.load(std::memory_order_relaxed);
            std::snprintf(buf, sizeof(buf), "%s %.1f BPM", playing ? "\xe2\x80\xa2" : "", vis->bpm.load(std::memory_order_relaxed));
            chip(dl, ImVec2(x, y), buf[0] == ' ' ? buf + 1 : buf, playing ? P.b : P.textDim, x);
            if (curBlock >= 0 && curBlock < phrase.numBlocks)
            {
                const int cutTotal = frozen ? phrase.numCuts : phrase.blocks[curBlock].numCuts;
                std::snprintf(buf, sizeof(buf), trn("%d CUTS", cutTotal), cutTotal);
                chip(dl, ImVec2(x, y), buf, P.blockColor(curBlock), x);
            }
        }

        // freeze tab centred on the LIVE CUTS titlebar, in line with the panel title
        freezeTab(dl, ImVec2((a.x + b.x) * 0.5f, a.y + 14.f * s + fs(fBold) * 0.5f + 1.f * s));

        const float gapY = 10.f * s;
        const float laneH = (ib.y - ia.y - gapY);
        // the gate's step sequencer gets more room than the phrase map: its cells are drawn into
        const ImVec2 pa = ia, pb(ib.x, ia.y + laneH * (algoFromParams(pv) == kAlgoGate ? 0.6f : 0.42f));
        const ImVec2 sa(ia.x, pb.y + gapY), sb = ib;

        // ===== phrase map (trance gate: a one-bar step sequencer instead) =====
        // The gate's unfilled area is fully transparent, so use a pure black/white backdrop there.
        const ImVec4 gateInset = P.dark ? hex(0x000000) : hex(0xFFFFFF);
        inset(dl, pa, pb, 10.f * s, &gateInset);
        if (algoFromParams(pv) == kAlgoGate)
            drawGateSequencer(dl, pa, pb, dryNow);
        else
        {
            const float pad = 10.f * s;
            const float x0 = pa.x + pad, x1 = pb.x - pad;
            const float w = x1 - x0;
            const float rulerH = 14.f * s;
            const float y0 = pa.y + pad, y1 = pb.y - rulerH - 4.f * s;
            const float midY = (y0 + y1) * 0.5f;
            const float maxH = (y1 - y0);

            // Static two-bar window, matching the output scope below. The phrase length is
            // randomly 1-4 bars; scaling the map to the whole phrase kept changing its horizontal
            // scale, which made the same chops look different from one phrase to the next.
            const float twoBars = 2.f * static_cast<float>(subdiv);
            const float viewUnits = std::min(static_cast<float>(total), twoBars);
            const int anchor = frozen ? vis->freezeAnchorUnit.load(std::memory_order_relaxed) : 0;
            const float wantedStart = (frozen && anchor > 0)
                ? static_cast<float>(anchor) - viewUnits   // frozen: the exact captured window
                : unitPos - viewUnits;                     // live: the last two bars
            // A two-bar window can cross a phrase boundary. When it does, place the previous
            // phrase to the left of zero so the map still shows what was actually captured.
            const bool wrapped = frozen && anchor > 0 && viewUnits < static_cast<float>(total) && wantedStart < 0.f;
            const float start = wrapped ? wantedStart
                                        : std::max(0.f, std::min(static_cast<float>(total) - viewUnits, wantedStart));
            const float end = start + viewUnits;
            const float uw = w / viewUnits;
            auto X = [&](float u) { return x0 + (u - start) * uw; };

            struct MapLayer { const LiveCutVis::Phrase* ph; float shift; bool current; };
            MapLayer layers[2];
            int layerCount = 0;
            layers[layerCount++] = { &phrase, 0.f, true };
            if (wrapped)
            {
                if (prevPhrase.totalUnits > 0 && prevPhrase.numBlocks > 0)
                    layers[layerCount++] = { &prevPhrase, -static_cast<float>(prevPhrase.totalUnits), false };
                else
                    layers[layerCount++] = { &phrase, -static_cast<float>(total), false };
            }

            dl->PushClipRect(ImVec2(pa.x + 1.f, pa.y), ImVec2(pb.x - 1.f, pb.y), true);

            // ruler
            const int u0 = static_cast<int>(std::floor(start));
            const int u1 = static_cast<int>(std::ceil(end));
            const int barsInPhrase = std::max(1, total / subdiv);
            auto wrappedBar = [barsInPhrase](int b) {
                return ((b % barsInPhrase) + barsInPhrase) % barsInPhrase + 1;
            };
            for (int u = u0; u <= u1; ++u)
            {
                const float x = X(static_cast<float>(u));
                const bool bar = ((u % subdiv) + subdiv) % subdiv == 0;
                if (bar)
                {
                    dl->AddLine(ImVec2(x, y0 - 2.f * s), ImVec2(x, pb.y - 4.f * s), U32(P.textFaint, 0.45f), 1.f);
                    if (u < static_cast<int>(std::ceil(end)))
                    {
                        char bb[16];
                        std::snprintf(bb, sizeof(bb), "%d", wrappedBar(static_cast<int>(std::floor(static_cast<float>(u) / static_cast<float>(subdiv)))));
                        text(dl, fSmall, ImVec2(x + 4.f * s, pb.y - rulerH - 2.f * s), U32(P.textFaint), bb);
                    }
                }
                else if (uw > 4.f * s)
                {
                    dl->AddLine(ImVec2(x, pb.y - 6.f * s), ImVec2(x, pb.y - 3.f * s), U32(P.textFaint, 0.6f), 1.f);
                }
            }

            if (phrase.numBlocks == 0)
                textCentered(dl, fSmall, ImVec2((x0 + x1) * 0.5f, midY), U32(P.textFaint), "no phrase yet");

            // blocks and cuts
            const float dim = dryNow ? 0.35f : 1.f;
            for (int li = 0; li < layerCount; ++li)
            {
                const MapLayer& layer = layers[li];
                const LiveCutVis::Phrase& ph = *layer.ph;
                for (int bi = 0; bi < ph.numBlocks; ++bi)
                {
                    const LiveCutVis::Block& blk = ph.blocks[bi];
                    const ImVec4 bc = P.blockColor(bi);
                    const float bu0 = static_cast<float>(blk.startUnit) + layer.shift;
                    const float bu1 = bu0 + static_cast<float>(blk.units);
                    if (bu1 < start || bu0 > end)
                        continue;
                    const float bx0 = X(bu0);
                    const float bx1 = X(bu1);
                    if (bx1 < x0 || bx0 > x1)
                        continue;
                    const bool isCurBlock = layer.current && bi == curBlock;

                    dl->AddRectFilled(ImVec2(bx0 + 1.f, y0), ImVec2(bx1 - 1.f, y1), U32(bc, (isCurBlock ? 0.10f : 0.05f) * dim), 5.f * s);
                    dl->AddRect(ImVec2(bx0 + 1.f, y0), ImVec2(bx1 - 1.f, y1), U32(bc, (isCurBlock ? 0.45f : 0.18f) * dim), 5.f * s, 0, 1.f);

                    float cx = bx0;
                    for (int ci = 0; ci < blk.numCuts; ++ci)
                    {
                        const int gi = blk.firstCut + ci;
                        if (gi < 0 || gi >= ph.numCuts)
                            break;
                        const LiveCutVis::Cut& cut = ph.cuts[gi];
                        const float cw = cut.units * uw;
                        const float h = maxH * (0.30f + 0.62f * std::min(1.f, std::max(0.f, cut.amp)));
                        const float cy0 = midY - h * 0.5f, cy1 = midY + h * 0.5f;
                        const float inner = std::min(1.5f * s, cw * 0.15f);
                        const float dx1 = cx + std::max(1.f, cw * std::min(1.f, std::max(0.f, cut.duty)));

                        const bool isCur = layer.current && gi == curCut;
                        const bool past = ! layer.current || (isCurBlock ? gi < curCut : bi < curBlock);
                        const float al = (isCur ? 1.f : (past ? 0.62f : 0.28f)) * dim;

                        if (isCur && ! dryNow)
                            glow(dl, ImVec2(cx + inner, cy0), ImVec2(cx + cw - inner, cy1), bc, 3.f * s, 1.4f);

                        gradRect(dl, ImVec2(cx + inner, cy0), ImVec2(std::max(cx + inner + 1.f, dx1 - inner), cy1),
                                 withA(mix(bc, P.text, isCur ? 0.25f : 0.f), al), withA(bc, al), 3.f * s);
                        if (cw * (1.f - cut.duty) > 2.f)
                            dl->AddRect(ImVec2(dx1 - inner, cy0), ImVec2(cx + cw - inner, cy1), U32(bc, al * 0.6f), 3.f * s, 0, 1.f);
                        if (isCur)
                            dl->AddRect(ImVec2(cx + inner, cy0), ImVec2(cx + cw - inner, cy1), U32(P.text, 0.9f * dim), 3.f * s, 0, 1.5f * s);

                        if (std::fabs(cut.cents) > 1.f && cw > 6.f * s)
                        {
                            const float py = midY - (cut.cents / 2400.f) * h * 0.45f;
                            dl->AddLine(ImVec2(cx + inner + 2.f * s, py), ImVec2(cx + cw - inner - 2.f * s, py),
                                        U32(P.onAccent, 0.8f * al), 1.5f * s);
                        }
                        // reverb throw: ripple in the top-right corner, size by send level
                        if (cut.verb > 0.001f && cw > 7.f * s)
                        {
                            const ImVec2 rc(cx + cw - inner - 5.f * s, cy0 + 5.f * s);
                            const ImU32 rcol = U32(P.onAccent, 0.95f * std::max(al, 0.4f));
                            dl->AddCircleFilled(rc, 1.8f * s, rcol, 10);
                            dl->AddCircle(rc, (2.8f + 2.2f * cut.verb) * s, rcol, 14, 1.f * s);
                        }
                        // euclid slice: this cut replays audio from later in the block
                        if (cut.offset > 0.01f && cw > 14.f * s && blk.kind != kBlockGate) // gate steps play in place
                        {
                            char ob[16];
                            std::snprintf(ob, sizeof(ob), "+%d", static_cast<int>(cut.offset + 0.5f));
                            text(dl, fSmall, ImVec2(cx + inner + 3.f * s, cy0 + 1.f * s), U32(P.onAccent, 0.9f * al), ob);
                        }
                        if (std::fabs(cut.pan) > 0.02f && cw > 8.f * s)
                        {
                            const float pxm = cx + cw * 0.5f + cut.pan * (cw * 0.5f - inner - 3.f * s);
                            dl->AddCircleFilled(ImVec2(pxm, cy1 - 4.f * s), 1.8f * s, U32(P.onAccent, 0.85f * al), 10);
                        }
                        cx += cw;
                    }
                }
            }

            // playhead: when the window wraps, the head near the end of the phrase belongs to the
            // negative (previous-phrase) half of the view.
            if (phrase.numBlocks > 0)
            {
                float head = unitPos;
                if (wrapped && head > static_cast<float>(anchor) + 0.001f)
                    head -= static_cast<float>(total);
                head = std::max(start, std::min(end, head));
                const float px = X(head);
                dl->AddLine(ImVec2(px, y0 - 4.f * s), ImVec2(px, y1 + 4.f * s), U32(P.text, 0.9f), 1.5f * s);
                dl->AddTriangleFilled(ImVec2(px - 5.f * s, y0 - 6.f * s), ImVec2(px + 5.f * s, y0 - 6.f * s),
                                      ImVec2(px, y0), U32(P.text));
            }

            if (dryNow)
            {
                char buf[48];
                std::snprintf(buf, sizeof(buf), trn("DRY  \xc2\xb7  fill starts in %d bar%s", cycleBars - fillBars - barInCycle), cycleBars - fillBars - barInCycle,
                              cycleBars - fillBars - barInCycle == 1 ? "" : "s");
                const ImVec2 ts = textSize(fBold, buf);
                const ImVec2 c((pa.x + pb.x) * 0.5f, (pa.y + pb.y) * 0.5f);
                dl->AddRectFilled(ImVec2(c.x - ts.x * 0.5f - 12.f * s, c.y - ts.y * 0.5f - 6.f * s),
                                  ImVec2(c.x + ts.x * 0.5f + 12.f * s, c.y + ts.y * 0.5f + 6.f * s), U32(P.inset, 0.92f), 8.f * s);
                textCentered(dl, fBold, c, U32(P.textDim), buf);
            }

            dl->PopClipRect();
        }

        // ===== scrolling output + envelopes =====
        inset(dl, sa, sb, 10.f * s);
        {
            // envelope lane toggles (top right)
            static const char* const envNames[6] = { "AMP", "BITS", "RATE", "COMB", "LPF", "VERB" };
            const ImVec4 envCols[6] = { P.text, P.c, P.rec, P.b, P.a, mix(P.b, P.text, 0.45f) };
            MiniButton envBtns[6];
            {
                float x = sb.x - 6.f * s;
                for (int k = 5; k >= 0; --k)
                {
                    const float pw = pillWidth(envNames[k]);
                    ImGui::PushID(k + 400);
                    envBtns[k] = miniButton("##envlane", ImVec2(x - pw, sa.y + 5.f * s), ImVec2(x, sa.y + 23.f * s));
                    ImGui::PopID();
                    if (envBtns[k].clicked)
                        showEnv[k] = ! showEnv[k];
                    x -= pw + 4.f * s;
                }
            }
            const ZoomButtons zb = zoomButtons("scopezoom", sb, zScope, 0.5f, 32.f);
            const bool viewHot = zoomInput("##scopeview", sa, sb, zScope, 0.5f, 32.f, false);

            const float pad = 8.f * s;
            const float x0 = sa.x + pad, x1 = sb.x - pad;
            const float w = x1 - x0;
            const float midY = (sa.y + sb.y) * 0.5f;
            const float hh = (sb.y - sa.y) * 0.5f - pad;
            const float envTop = sa.y + 28.f * s, envBot = sb.y - pad;

            dl->PushClipRect(ImVec2(sa.x + 1.f, sa.y), ImVec2(sb.x - 1.f, sb.y), true);

            const int N = LiveCutVis::kScopeColumns;
            const float colsPerView = std::min(static_cast<float>(N), (N / float(LiveCutVis::kScopeBars)) * 2.f / zScope.time);
            const uint32_t wr = vis->scopeWrite.load(std::memory_order_acquire);
            // one point per pixel (at most), drawn as antialiased bands and contours
            const int npx = std::max(2, std::min(std::min(static_cast<int>(w / std::max(1.f, 1.f * s)), kScopePts - 1),
                                                 static_cast<int>(colsPerView)));
            const float pxw = w / (npx - 1);
            const float firstCol = N - colsPerView;
            const float ampZ = zScope.amp;

            dl->AddLine(ImVec2(x0, midY), ImVec2(x1, midY), U32(P.textFaint, 0.35f), 1.f);

            auto shape = [ampZ](float v) {
                const float a2 = std::min(1.f, std::fabs(v) * ampZ);
                return (v < 0.f ? -1.f : 1.f) * std::pow(a2, 0.7f);
            };

            int n = 0;
            const ImU32 ghostCol = U32(P.textDim, P.dark ? 0.10f : 0.14f);
            for (int p = 0; p < npx; ++p)
            {
                const int c0 = static_cast<int>(firstCol + (p - 0.5f) * colsPerView / (npx - 1));
                const int c1 = std::max(c0 + 1, static_cast<int>(firstCol + (p + 0.5f) * colsPerView / (npx - 1)));
                float mn = 1e9f, mx = -1e9f, in = 0.f;
                float env = 0.f, bits = 0.f, rate = 0.f, comb = 0.f, lpf = 0.f, verb = 0.f;
                int cnt = 0;
                uint8_t flags = 0;
                int blk = -1;
                bool silent = true, bypass = true;
                for (int c = std::max(0, c0); c < std::min(N, c1); ++c)
                {
                    // column c in [0,N): oldest at 0, newest at N-1
                    const int64_t abs = static_cast<int64_t>(wr) - N + c;
                    if (abs < 0)
                        continue;
                    const int ri = static_cast<int>(abs % N);
                    ++cnt;
                    mn = std::min(mn, vis->scopeMin[ri]);
                    mx = std::max(mx, vis->scopeMax[ri]);
                    in = std::max(in, vis->scopeIn[ri]);
                    env += vis->scopeEnv[ri];
                    bits += vis->scopeBits[ri];
                    rate += vis->scopeRate[ri];
                    comb += vis->scopeComb[ri];
                    lpf += std::fabs(vis->scopeLP[ri]);
                    verb = std::max(verb, vis->scopeVerb[ri]);
                    const uint8_t f = vis->scopeFlags[ri];
                    flags |= f;
                    if (vis->scopeBlock[ri] >= 0 && blk < 0)
                        blk = vis->scopeBlock[ri];
                    if (! (f & LiveCutVis::kFlagSilent))
                        silent = false;
                    if (! (f & LiveCutVis::kFlagBypass))
                        bypass = false;
                }
                if (cnt == 0)
                    continue;

                const float x = x0 + p * pxw;
                if (mx < mn) { mx = 0.f; mn = 0.f; }
                const float ih = std::pow(std::min(1.f, in * ampZ), 0.7f) * hh;
                const ImVec4 bc = bypass ? P.textDim : P.blockColor(blk);
                const float al = bypass ? 0.45f : (blk < 0 ? 0.3f : (silent ? 0.35f : 0.95f));

                sX[n] = x;
                sGTop[n] = midY - ih;
                sGBot[n] = midY + ih;
                sGCol[n] = ghostCol;
                sTop[n] = std::min(midY - shape(mx) * hh, midY - 0.5f);
                sBot[n] = std::max(midY - shape(mn) * hh, midY + 0.5f);
                sFill[n] = U32(bc, al * 0.62f);
                sLine[n] = U32(bc, al);
                sFlags[n] = flags;
                sBlk[n] = static_cast<int16_t>(blk);
                sBypass[n] = bypass;

                const float inv = 1.f / cnt;
                const float vals[6] = {
                    std::min(1.f, env * inv),
                    std::max(0.f, std::min(1.f, (bits * inv - 1.f) / 31.f)),
                    std::max(0.f, std::min(1.f, std::log(std::max(441.f, rate * inv) / 441.f) / std::log(100.f))),
                    std::max(0.f, std::min(1.f, comb * inv / 50.f)),
                    std::max(0.f, std::min(1.f, std::log(std::max(20.f, lpf * inv) / 20.f) / std::log(1000.f))),
                    std::min(1.f, verb),
                };
                for (int k = 0; k < 6; ++k)
                    envPts[k][n] = ImVec2(x, envBot + (envTop - envBot) * vals[k]);
                ++n;
            }
            const int envN = n;

            // bar / beat grid
            for (int i = 0; i < n; ++i)
            {
                if (sFlags[i] & LiveCutVis::kFlagBar)
                    dl->AddLine(ImVec2(sX[i], sa.y + 4.f * s), ImVec2(sX[i], sb.y - 4.f * s), U32(P.textFaint, 0.5f), 1.f);
                else if (sFlags[i] & LiveCutVis::kFlagBeat)
                    dl->AddLine(ImVec2(sX[i], sb.y - 10.f * s), ImVec2(sX[i], sb.y - 4.f * s), U32(P.textFaint, 0.6f), 1.f);
            }

            // input ghost, amplitude-envelope fill, output band + antialiased edges
            fillBand(dl, sX, sGTop, sGBot, sGCol, n);
            if (showEnv[0] && n >= 2)
            {
                const ImU32 ef = U32(P.text, 0.05f);
                for (int i = 0; i < n; ++i) { sEnvY[i] = envPts[0][i].y; sEnvB[i] = envBot; sEnvC[i] = ef; }
                fillBand(dl, sX, sEnvY, sEnvB, sEnvC, n);
            }
            fillBand(dl, sX, sTop, sBot, sFill, n);
            contour(dl, sX, sTop, sLine, n, std::max(1.f, 1.2f * s));
            contour(dl, sX, sBot, sLine, n, std::max(1.f, 1.2f * s));

            // block / cut markers
            for (int i = 0; i < n; ++i)
            {
                if (sBypass[i])
                    continue;
                const float x = sX[i];
                if (sFlags[i] & LiveCutVis::kFlagBlockStart)
                {
                    const ImVec4 bc = P.blockColor(sBlk[i]);
                    dl->AddLine(ImVec2(x, sa.y + 2.f * s), ImVec2(x, sb.y - 2.f * s), U32(bc, 0.9f), 1.5f * s);
                    dl->AddTriangleFilled(ImVec2(x, sa.y + 2.f * s), ImVec2(x + 7.f * s, sa.y + 2.f * s),
                                          ImVec2(x, sa.y + 9.f * s), U32(bc));
                }
                else if (sFlags[i] & LiveCutVis::kFlagCutStart)
                {
                    dl->AddLine(ImVec2(x, sa.y + 10.f * s), ImVec2(x, sb.y - 10.f * s), U32(P.text, 0.22f), 1.f);
                }
            }

            // envelope lines on top of the waveform
            const bool fxOn[6] = { true, pv[LVC_CRUSHER] > 0.5f, pv[LVC_CRUSHER] > 0.5f, pv[LVC_COMB] > 0.5f, pv[LVC_FILTER] > 0.5f,
                                   pv[LVC_REVERB] > 0.5f };
            for (int k = 5; k >= 0; --k)
            {
                if (! showEnv[k] || envN < 2)
                    continue;
                dl->AddPolyline(envPts[k], envN, U32(P.shadow, 0.8f), 0, 3.5f * s);
                dl->AddPolyline(envPts[k], envN, U32(envCols[k], fxOn[k] ? 0.95f : 0.35f), 0, 1.5f * s);
            }

            // lane label
            {
                char lbl[48];
                const float bars = 2.f / zScope.time;
                if (bars >= 0.999f)
                    std::snprintf(lbl, sizeof(lbl), trn("OUTPUT  \xc2\xb7  LAST %.3g BAR%s", bars > 1.001f ? 2 : 1), bars, bars > 1.001f ? "S" : "");
                else
                {
                    const float beats = bars * std::max(1.f, vis->beatsPerBar.load(std::memory_order_relaxed));
                    std::snprintf(lbl, sizeof(lbl), trn("OUTPUT  \xc2\xb7  LAST %.3g BEAT%s", beats > 1.001f ? 2 : 1), beats, beats > 1.001f ? "S" : "");
                }
                const ImVec2 ls = textSize(fSmall, lbl);
                const ImVec2 la(sa.x + 6.f * s, sa.y + 5.f * s);
                dl->AddRectFilled(la, ImVec2(la.x + ls.x + 12.f * s, la.y + ls.y + 4.f * s), U32(P.inset, 0.85f), 6.f * s);
                text(dl, fSmall, ImVec2(la.x + 6.f * s, la.y + 2.f * s), U32(P.textDim), lbl);
            }

            // "now" edge
            dl->AddRectFilledMultiColor(ImVec2(x1 - 30.f * s, sa.y), ImVec2(sb.x, sb.y), U32(P.b, 0.f), U32(P.b, 0.12f),
                                        U32(P.b, 0.12f), U32(P.b, 0.f));

            dl->PopClipRect();

            for (int k = 0; k < 6; ++k)
                envPill(dl, envBtns[k], envNames[k], envCols[k], showEnv[k]);
            if (viewHot)
                zoomHint(dl, sa, sb, false);
            drawZoomButtons(dl, zb, zScope);
        }
    }

    // ---- control panels ----

    // ---- subdivision helpers (meter aware) ----

    enum SubdivKind { kSubStraight = 0, kSubTriplet, kSubOther };

    // classify subdivision option i under the current time signature and build a musical label
    SubdivKind subdivInfo(int i, char* label, size_t sz) const
    {
        const float bpb = vis != nullptr ? vis->beatsPerBar.load(std::memory_order_relaxed) : 4.f;
        const float unit = vis != nullptr ? vis->beatUnit.load(std::memory_order_relaxed) : 4.f;
        const double quarters = std::max(0.25, bpb * 4.0 / std::max(1.f, unit));
        const double pq = LVC_SUBDIV_OPTIONS[i] / quarters; // units per quarter note

        static const double straight[6] = { 0.5, 1.0, 2.0, 4.0, 8.0, 16.0 };
        for (double v : straight)
            if (std::fabs(pq - v) < 1e-3)
            {
                std::snprintf(label, sz, "1/%d", static_cast<int>(4.0 * v + 0.5));
                return kSubStraight;
            }
        static const double triplet[5] = { 0.75, 1.5, 3.0, 6.0, 12.0 };
        for (double v : triplet)
            if (std::fabs(pq - v) < 1e-3)
            {
                std::snprintf(label, sz, "1/%dT", static_cast<int>(4.0 * v / 1.5 + 0.5));
                return kSubTriplet;
            }
        std::snprintf(label, sz, tr("%ld/bar"), LVC_SUBDIV_OPTIONS[i]);
        return kSubOther;
    }

    // option of the wanted kind whose rate is closest (in octaves) to `target` units per bar; -1 if none
    int nearestSubdiv(SubdivKind want, double target) const
    {
        int best = -1;
        double bestDist = 1e9;
        char tmp[16];
        for (int i = 0; i < 7; ++i)
        {
            if (subdivInfo(i, tmp, sizeof(tmp)) != want)
                continue;
            const double d = std::fabs(std::log2(LVC_SUBDIV_OPTIONS[i] / target));
            if (d < bestDist - 1e-6)
            {
                bestDist = d;
                best = i;
            }
        }
        return best;
    }

    // small pill button; returns true when clicked
    bool pillButton(ImDrawList* dl, const char* id, const char* label, ImVec2 a, ImVec2 b, bool lit, bool enabled = true)
    {
        ImGui::SetCursorScreenPos(a);
        const bool clicked = ImGui::InvisibleButton(id, b - a) && enabled;
        const bool hov = ImGui::IsItemHovered() && enabled;
        const float rr = (b.y - a.y) * 0.5f;
        const float en = enabled ? 1.f : 0.4f;
        if (lit)
            gradRectTheme(dl, a, b, rr, 0.60f * en);
        else
        {
            dl->AddRectFilled(a, b, U32(P.text, hov ? 0.10f : 0.05f), rr);
            dl->AddRect(a, b, U32(hov ? withA(P.c, 0.6f) : P.panelBorder), rr, 0, 1.f);
        }
        textCentered(dl, fBold, (a + b) * 0.5f,
                     U32(lit ? P.onAccent : (enabled ? (hov ? P.text : P.textDim) : P.textFaint)), label);
        if (hov)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        return clicked;
    }

    void drawSequencePanel(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        float y = panel(dl, a, b, "SEQUENCE");
        if (panelDice(dl, "seqdice", a, b))
            randomize(kDiceSequence);
        // the auto slicer itself: off lets the input run straight through the effects
        toggle(dl, LVC_SLICER, ImVec2(b.x - 26.f * s - 11.f * s - 10.f * s - 38.f * s, a.y + 11.f * s));
        if (ImGui::IsItemHovered())
            tooltip(pv[LVC_SLICER] > 0.5f ? "Auto slicer on: click to let the input run straight through the effects"
                                                    : "Auto slicer off: the input runs straight through the effects");
        const float x0 = a.x + 16.f * s, x1 = b.x - 16.f * s;
        const float w = x1 - x0;

        // ---- subdivision + triplet switch ----
        const int cur = std::max(0, std::min(6, static_cast<int>(pv[LVC_SUBDIV] + 0.5f)));
        char curLabel[16];
        const SubdivKind curKind = subdivInfo(cur, curLabel, sizeof(curLabel));

        text(dl, fSmall, ImVec2(x0, y + 2.f * s), U32(P.textDim), "SUBDIVISION");
        {
            const float bw = 72.f * s, bh = 20.f * s;
            const ImVec2 ba(x1 - bw, y - 2.f * s), bb(x1, y - 2.f * s + bh);
            const int target = curKind == kSubTriplet
                ? nearestSubdiv(kSubStraight, LVC_SUBDIV_OPTIONS[cur] / 1.5)
                : nearestSubdiv(kSubTriplet, LVC_SUBDIV_OPTIONS[cur] * (curKind == kSubStraight ? 1.5 : 1.0));
            if (pillButton(dl, "##triplet", "TRIPLET", ba, bb, curKind == kSubTriplet, target >= 0) && target >= 0)
                setParamGesture(LVC_SUBDIV, static_cast<float>(target));
        }
        y += fs(fSmall) + 9.f * s;

        static const char* const subdivs[7] = { "6", "8", "12", "16", "18", "24", "32" };
        bool marks[7];
        char tmp[16];
        for (int i = 0; i < 7; ++i)
            marks[i] = subdivInfo(i, tmp, sizeof(tmp)) == kSubTriplet;
        segmented(dl, LVC_SUBDIV, subdivs, 7, ImVec2(x0, y), ImVec2(x1, y + 28.f * s), true, marks);
        y += 28.f * s + 6.f * s;

        {
            char cap[48];
            if (curKind == kSubStraight)
                std::snprintf(cap, sizeof(cap), tr("%s notes"), curLabel);
            else if (curKind == kSubTriplet)
                std::snprintf(cap, sizeof(cap), tr("%s  \xc2\xb7  triplets"), curLabel);
            else
                std::snprintf(cap, sizeof(cap), "%s", curLabel);
            text(dl, fSmall, ImVec2(x0, y), U32(curKind == kSubTriplet ? P.c : P.textDim), cap);
            // legend for the triplet dots
            const char* leg = "\xe2\x80\xa2 = triplet";
            textRight(dl, fSmall, ImVec2(x1, y), U32(P.textFaint), leg);
        }
        y += fs(fSmall) + 14.f * s;

        // ---- shortest cut ----
        text(dl, fSmall, ImVec2(x0, y), U32(P.textDim), "SHORTEST CUT");
        y += fs(fSmall) + 7.f * s;
        static const char* const mincut[3] = { "ANY", "1/16", "1/8" };
        segmented(dl, LVC_MINCUT, mincut, 3, ImVec2(x0, y), ImVec2(x1, y + 26.f * s));
        y += 26.f * s + 16.f * s;

        rangeSlider(dl, LVC_MINPHRS, LVC_MAXPHRS, "PHRASE (BARS)", ImVec2(x0, y), w);
        y += 56.f * s;

        // ---- fill mode ----
        dl->AddLine(ImVec2(x0, y + 2.f * s), ImVec2(x1, y + 2.f * s), U32(P.panelBorder), 1.f);
        const bool fillOn = pv[LVC_FILLMODE] > 0.5f;
        y += 10.f * s;
        fxHeader(dl, x0, x1, y, "FILL MODE", LVC_FILLMODE);
        y += 28.f * s;

        const float half = (w - 8.f * s) * 0.5f;
        text(dl, fSmall, ImVec2(x0, y), U32(P.textDim, fillOn ? 1.f : 0.6f), "EVERY (BARS)");
        text(dl, fSmall, ImVec2(x0 + half + 8.f * s, y), U32(P.textDim, fillOn ? 1.f : 0.6f), "SLICE LAST");
        y += fs(fSmall) + 5.f * s;
        static const char* const cycles[3] = { "8", "16", "32" };
        static const char* const lengths[4] = { "1", "2", "4", "8" };
        segmented(dl, LVC_FILLCYCLE, cycles, 3, ImVec2(x0, y), ImVec2(x0 + half, y + 24.f * s), fillOn);
        segmented(dl, LVC_FILLBARS, lengths, 4, ImVec2(x0 + half + 8.f * s, y), ImVec2(x1, y + 24.f * s), fillOn);
        y += 24.f * s + 10.f * s;

        // cycle map: one cell per bar, fill bars highlighted, current bar marked
        {
            const int cycle = static_cast<int>(LVC_FILLCYCLE_OPTIONS[std::max(0, std::min(2, static_cast<int>(pv[LVC_FILLCYCLE] + 0.5f)))]);
            const int fbars = std::min(cycle, static_cast<int>(LVC_FILLBARS_OPTIONS[std::max(0, std::min(3, static_cast<int>(pv[LVC_FILLBARS] + 0.5f)))]));
            const int cur = (vis != nullptr && vis->fillMode.load(std::memory_order_relaxed))
                          ? vis->barInCycle.load(std::memory_order_relaxed) : -1;
            const float ch = std::max(10.f * s, b.y - 14.f * s - y);
            if (ch > 3.f * s)
            {
                const float cw = w / cycle;
                for (int i = 0; i < cycle; ++i)
                {
                    const ImVec2 ca(x0 + i * cw + 0.75f * s, y), cb(x0 + (i + 1) * cw - 0.75f * s, y + ch);
                    const bool isFill = i >= cycle - fbars;
                    const float al = fillOn ? 1.f : 0.4f;
                    if (isFill)
                        gradRectTheme(dl, ca, cb, 2.f * s, al);
                    else
                        dl->AddRectFilled(ca, cb, U32(P.track, 1.2f), 2.f * s);
                    if (i == cur && fillOn)
                        dl->AddRect(ImVec2(ca.x - 1.f * s, ca.y - 1.f * s), ImVec2(cb.x + 1.f * s, cb.y + 1.f * s), U32(P.text), 2.f * s, 0, 1.5f * s);
                }
            }
        }
    }

    void drawAlgorithmPanel(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        const int algo = algoFromParams(pv);
        float y = panel(dl, a, b, "ALGO", kAlgoNames[algo], algo);
        if (panelDice(dl, "algodice", a, b))
            randomize(kDiceAlgorithm);
        const float x0 = a.x + 16.f * s, x1 = b.x - 16.f * s;
        const float w = x1 - x0;

        // description
        {
            const char* desc = tr(kAlgoDescriptions[algo]);
            const ImVec2 sz = fSmall->CalcTextSizeA(fs(fSmall), FLT_MAX, w, desc);
            dl->AddText(fSmall, fs(fSmall), ImVec2(x0, y - 4.f * s), U32(P.textDim), desc, nullptr, w);
            y += sz.y + 12.f * s;
        }

        const float r = 18.f * s;
        const float row = r * 2.f + 40.f * s;
        switch (algo)
        {
        case kAlgoCutProc11:
            knob(dl, LVC_STUTTER, "STUTTER", ImVec2(x0 + w * 0.25f, y + r), r);
            knob(dl, LVC_AREA, "AREA", ImVec2(x0 + w * 0.75f, y + r), r);
            y += row;
            rangeKnob(dl, LVC_MINREP, LVC_MAXREP, "REPEATS", ImVec2(x0, y), w);
            y += 64.f * s;
            break;
        case kAlgoWarpCut:
            knob(dl, LVC_STRAIGHT, "STRAIGHT", ImVec2(x0 + w * 0.25f, y + r), r);
            knob(dl, LVC_REGULAR, "REGULAR", ImVec2(x0 + w * 0.75f, y + r), r);
            y += row;
            knob(dl, LVC_RITARD, "RITARD", ImVec2(x0 + w * 0.25f, y + r), r);
            knob(dl, LVC_SPEED, "SPEED", ImVec2(x0 + w * 0.75f, y + r), r);
            y += row;
            break;
        case kAlgoSQPusher:
        {
            const float rb = 24.f * s;
            knob(dl, LVC_ACTIVITY, "ACTIVITY", ImVec2(x0 + w * 0.5f, y + rb), rb);
            y += rb * 2.f + 42.f * s;
            break;
        }
        case kAlgoEuclid:
        {
            knob(dl, LVC_EUDENSITY, "DENSITY", ImVec2(x0 + w * 0.25f, y + r), r);
            knob(dl, LVC_EUCHANCE, "CHANCE", ImVec2(x0 + w * 0.75f, y + r), r);
            y += row;
            text(dl, fSmall, ImVec2(x0, y), U32(P.textDim), "SLICE");
            textRight(dl, fSmall, ImVec2(x1, y), U32(P.textFaint), "which hit's audio repeats");
            y += fs(fSmall) + 6.f * s;
            static const char* const slices[5] = { "1", "2", "3", "4", "RND" };
            segmented(dl, LVC_EUSLICE, slices, 5, ImVec2(x0, y), ImVec2(x1, y + 24.f * s));
            y += 24.f * s + 12.f * s;
            break;
        }
        case kAlgoGate:
        {
            // gate clock = the slicer's subdivision, offered here with musical names (straight and triplet rates)
            {
                text(dl, fSmall, ImVec2(x0, y), U32(P.textDim), "RATE");
                textRight(dl, fSmall, ImVec2(x1, y), U32(P.textFaint), "length of one step");
                y += fs(fSmall) + 6.f * s;
                int opts[7], nOpts = 0;
                char labelBuf[7][16];
                const char* labels[7];
                for (int i = 0; i < 7; ++i)
                    if (subdivInfo(i, labelBuf[nOpts], sizeof(labelBuf[0])) != kSubOther)
                    {
                        labels[nOpts] = labelBuf[nOpts];
                        opts[nOpts++] = i;
                    }
                const float bh = 24.f * s;
                if (segmented(dl, LVC_SUBDIV, labels, nOpts, ImVec2(x0, y), ImVec2(x1, y + bh),
                              true, nullptr, opts, 1))
                    commitUndo(true);
                y += bh + 10.f * s;
            }
            static const char* const modes[2] = { "RANDOM", "PATTERN" };
            segmented(dl, LVC_GATEMODE, modes, 2, ImVec2(x0, y), ImVec2(x1, y + 24.f * s));
            y += 24.f * s + 10.f * s;
            const bool random = pv[LVC_GATEMODE] <= 0.5f;
            knob(dl, LVC_GATEDENSITY, "DENSITY", ImVec2(x0 + w * 0.25f, y + r), r, random);
            knob(dl, LVC_GATEVARY, "VARIATION", ImVec2(x0 + w * 0.75f, y + r), r, random);
            y += row;

            // what the gate envelope shapes; while it plays, the inner arcs show how far each one is pulled now
            text(dl, fSmall, ImVec2(x0, y - 6.f * s), U32(P.textDim), "ENVELOPE SHAPES");
            textRight(dl, fSmall, ImVec2(x1, y - 6.f * s), U32(P.textFaint), "depth");
            y += fs(fSmall) + 2.f * s;
            {
                const bool live = vis != nullptr && phrase.numBlocks > 0;
                const float env = live ? limit<float>(vis->gateEnv.load(std::memory_order_relaxed), 0.f, 1.f) : 1.f;
                const float vol = pv[LVC_GATEVOL], lp = pv[LVC_GATELP], hp = pv[LVC_GATEHP];
                char tv[24], tl[24], th[24];
                std::snprintf(tv, sizeof(tv), "%.0f%%", (1.f - vol * (1.f - env)) * 100.f);
                auto hz = [](float f, char* b, size_t n) {
                    if (f < 1000.f) std::snprintf(b, n, "%.0f Hz", f);
                    else std::snprintf(b, n, "%.1f kHz", f / 1000.f);
                };
                hz(gateLowpassHz(lp, env), tl, sizeof(tl));
                hz(gateHighpassHz(hp, env), th, sizeof(th));
                const float k = 1.f - env;
                knob(dl, LVC_GATEVOL, "VOLUME", ImVec2(x0 + w / 6.f, y + r), r, true, false, w / 3.f,
                     live ? vol * k : 0.f, live && vol > 0.f ? tv : nullptr, live ? 1.f - vol * k : -1.f);
                knob(dl, LVC_GATELP, "LOWPASS", ImVec2(x0 + w * 0.5f, y + r), r, true, false, w / 3.f,
                     live ? lp * k : 0.f, live && lp > 0.f ? tl : nullptr, live ? lp * k : -1.f);
                knob(dl, LVC_GATEHP, "HIGHPASS", ImVec2(x0 + w * 5.f / 6.f, y + r), r, true, false, w / 3.f,
                     live ? hp * k : 0.f, live && hp > 0.f ? th : nullptr, live ? hp * k : -1.f);
            }
            y += row;
            textCentered(dl, fSmall, ImVec2((x0 + x1) * 0.5f, y), U32(P.textFaint), "draw the steps in the LIVE CUTS view");
            y += fs(fSmall) + 10.f * s;
            break;
        }
        default:
            knob(dl, LVC_RAINTENSITY, "INTENSITY", ImVec2(x0 + w * 0.25f, y + r), r);
            knob(dl, LVC_RACURVE, "CURVE", ImVec2(x0 + w * 0.75f, y + r), r);
            y += row;
            break;
        }

        // live monitor in the remaining space
        const float mb = b.y - 14.f * s;
        if (mb - y > 60.f * s)
            drawAlgoMonitor(dl, ImVec2(x0 - 4.f * s, y), ImVec2(x1 + 4.f * s, mb), algo);
    }

    // ---- trance gate: one-bar step sequencer (replaces the phrase map in LIVE CUTS) ----
    // Always exactly one bar, steps at fixed places, everything edited in place:
    //   click                 open or mute one step (drawing switches the gate to pattern mode; in random mode the
    //                         cells show the bar that is playing)
    //   drag                  paint: opened steps are tied into one continuous slice
    //   wheel / right-drag    the step's envelope: up = attack (fade-in), down = decay (fade-out, pluck)
    //   shift + drag          bend the envelope's curve, like an automation curve
    // Tied steps play as one slice and are drawn as one block.

    float gateStepMs(int n) const
    {
        const float bpm = vis != nullptr ? vis->bpm.load(std::memory_order_relaxed) : 120.f;
        const float bpb = vis != nullptr ? vis->beatsPerBar.load(std::memory_order_relaxed) : 4.f;
        const float unit = vis != nullptr ? vis->beatUnit.load(std::memory_order_relaxed) : 4.f;
        const float barMs = 60000.f / std::max(1.f, bpm) * bpb * 4.f / std::max(1.f, unit);
        return barMs / std::max(1, n);
    }

    // a step's envelope as one bipolar amount: > 0 attack level, < 0 decay level, 0 none
    int gateShape(int st) const
    {
        const int a = gateEnvLevel(pv, st, false), d = gateEnvLevel(pv, st, true);
        return a > 0 ? a : -d;
    }

    void gateSetShape(int st, int v)
    {
        v = limit<int>(v, -(kGateEnvLevels - 1), kGateEnvLevels - 1);
        const uint32_t idx = LVC_GATEENV1 + st / 2;
        float nv = gateEnvWithLevel(pv[idx], st, false, std::max(0, v));
        nv = gateEnvWithLevel(nv, st, true, std::max(0, -v));
        if (nv != pv[idx])
            setParamGesture(idx, nv);
    }

    // write envelope amounts and curve tensions of n steps (nullptr = leave as is)
    void gateSetSteps(const int* shapes, const float* tensions, int n)
    {
        float ev[LVC_GATE_ENV_PARAMS], tv[LVC_GATE_TENSION_PARAMS];
        for (int k = 0; k < LVC_GATE_ENV_PARAMS; ++k) ev[k] = pv[LVC_GATEENV1 + k];
        for (int k = 0; k < LVC_GATE_TENSION_PARAMS; ++k) tv[k] = pv[LVC_GATETENSION1 + k];
        for (int st = 0; st < n; ++st)
        {
            if (shapes != nullptr)
            {
                ev[st / 2] = gateEnvWithLevel(ev[st / 2], st, false, std::max(0, shapes[st]));
                ev[st / 2] = gateEnvWithLevel(ev[st / 2], st, true, std::max(0, -shapes[st]));
            }
            if (tensions != nullptr)
                tv[st / 2] = gateTensionWith(tv[st / 2], st, tensions[st]);
        }
        for (int k = 0; k < LVC_GATE_ENV_PARAMS; ++k)
            if (ev[k] != pv[LVC_GATEENV1 + k]) setParamGesture(LVC_GATEENV1 + k, ev[k]);
        for (int k = 0; k < LVC_GATE_TENSION_PARAMS; ++k)
            if (tv[k] != pv[LVC_GATETENSION1 + k]) setParamGesture(LVC_GATETENSION1 + k, tv[k]);
    }

    void drawGateSequencer(ImDrawList* dl, ImVec2 a, ImVec2 b, bool dryNow)
    {
        const int n = std::min(LVC_GATE_MAX_STEPS, gateSteps());
        const bool random = pv[LVC_GATEMODE] <= 0.5f;
        const uint32_t m = gateShown();
        const float pad = 10.f * s;
        const float x0 = a.x + pad, x1 = b.x - pad;
        const ImVec4 gc = algoColor(kAlgoGate);
        const uint32_t tieMask = gateTiesShown();

        int shape[LVC_GATE_MAX_STEPS];
        float tension[LVC_GATE_MAX_STEPS];
        for (int st = 0; st < LVC_GATE_MAX_STEPS; ++st)
        {
            shape[st] = gateShape(st);
            tension[st] = gateTension(pv, st);
        }

        // ---- header: info on the left, pattern tools on the right ----
        const float hh = 20.f * s;
        const float hy = a.y + 8.f * s;
        float toolsLeft = x1;
        {
            const uint32_t used = n >= 32 ? 0xFFFFFFFFu : ((1u << n) - 1u);
            static const char* const labels[6] = { "CLEAR", "FILL", "INVERT", "FLAT", "<", ">" };
            static const char* const tips[6] = { "Mute every step", "Open every step (untied)", "Swap open and muted steps",
                                                 "Remove every step's envelope and curve",
                                                 "Shift steps and envelopes one step earlier", "Shift steps and envelopes one step later" };
            float bx = x1;
            for (int k = 5; k >= 0; --k)
            {
                const float bw = std::max(26.f * s, textSize(fBold, labels[k]).x + 18.f * s);
                const ImVec2 ba(bx - bw, hy), bb(bx, hy + hh);
                bx -= bw + 4.f * s;
                ImGui::PushID(k + 820);
                const bool clicked = pillButton(dl, "##gatetool", labels[k], ba, bb, false);
                if (ImGui::IsItemHovered())
                    tooltip("%s", tips[k]);
                ImGui::PopID();
                if (! clicked)
                    continue;
                if (k >= 4)
                {
                    // rotate the pattern with the envelopes, so each step keeps its shape
                    auto src = [&](int i) { return k == 4 ? (i + 1) % n : (i + n - 1) % n; };
                    uint32_t next = 0, nextTies = 0;
                    int ns[LVC_GATE_MAX_STEPS];
                    float nt[LVC_GATE_MAX_STEPS];
                    for (int i = 0; i < n; ++i)
                    {
                        if ((m >> src(i)) & 1u) next |= 1u << i;
                        // a tie moves with its step, except one that would wrap over the bar line
                        if (i + 1 < n && ((tieMask >> src(i)) & 1u) && src(i) + 1 < n && src(i + 1) == src(i) + 1)
                            nextTies |= 1u << i;
                        ns[i] = shape[src(i)];
                        nt[i] = tension[src(i)];
                    }
                    gateSetPattern((m & ~used) | next);
                    gateSetTies((tieMask & ~used) | nextTies);
                    gateSetSteps(ns, nt, n);
                }
                else if (k == 3)
                {
                    int zero[LVC_GATE_MAX_STEPS] = {};
                    float zf[LVC_GATE_MAX_STEPS] = {};
                    gateSetSteps(zero, zf, n);
                }
                else
                {
                    const uint32_t st = m & used;
                    const uint32_t next = k == 0 ? 0u : (k == 1 ? used : (~st & used));
                    gateSetPattern((m & ~used) | next);
                    gateSetTies(tieMask & ~used); // new steps start untied
                }
                commitUndo(true);
            }
            toolsLeft = bx;
        }

        // ---- the steps ----
        const float rulerH = 14.f * s;
        const float gy0 = hy + hh + 8.f * s, gy1 = b.y - pad - rulerH;
        if (gy1 - gy0 < 8.f * s)
            return;
        const float H = gy1 - gy0;
        const float cw = (x1 - x0) / n;
        const float gap = std::min(3.f * s, cw * 0.12f);

        ImGui::SetCursorScreenPos(ImVec2(x0, gy0));
        ImGui::InvisibleButton("##gateseq", ImVec2(x1 - x0, gy1 - gy0),
                               ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive(), activated = ImGui::IsItemActivated();
        ImGuiIO& io = ImGui::GetIO();
        int hoverStep = -1;
        {
            const ImVec2 mp = io.MousePos;
            if ((hov || act) && mp.x >= x0 && mp.x < x1)
                hoverStep = std::max(0, std::min(n - 1, static_cast<int>((mp.x - x0) / cw)));

            if (activated && hoverStep >= 0)
            {
                if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
                {
                    gateDragMode = 2; // envelope drag on this step
                    gateDragStep = hoverStep;
                    gateDragStart = shape[hoverStep];
                    gateDragY = mp.y;
                }
                else if (io.KeyShift)
                {
                    gateDragMode = 3; // bend this step's curve
                    gateDragStep = hoverStep;
                    gateDragStartF = tension[hoverStep];
                    gateDragY = mp.y;
                }
                else
                {
                    gateDragMode = 1; // painting open / muted steps
                    gatePaint(hoverStep, true);
                }
            }
            else if (act && gateDragMode == 1 && hoverStep >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                gatePaint(hoverStep, false);
            }
            else if (act && gateDragMode == 2 && ImGui::IsMouseDown(ImGuiMouseButton_Right))
            {
                // relative: every 10 px up = one attack level more (or one decay level less)
                const int v = gateDragStart + static_cast<int>(std::round((gateDragY - mp.y) / (10.f * s)));
                gateSetShape(gateDragStep, v);
                shape[gateDragStep] = gateShape(gateDragStep);
                hoverStep = gateDragStep;
            }
            else if (act && gateDragMode == 3 && ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                // relative: 100 px of travel sweeps from straight to fully bent
                const float t = limit<float>(gateDragStartF + (gateDragY - mp.y) / (100.f * s), -1.f, 1.f);
                const uint32_t idx = LVC_GATETENSION1 + gateDragStep / 2;
                const float nv = gateTensionWith(pv[idx], gateDragStep, t);
                if (nv != pv[idx])
                    setParamGesture(idx, nv);
                tension[gateDragStep] = gateTension(pv, gateDragStep);
                hoverStep = gateDragStep;
            }
            if (! act)
                gateDragMode = 0;

            // wheel: up = attack, down = decay (touchpads scroll in fractions, so they are accumulated)
            if (hov && hoverStep >= 0 && io.MouseWheel != 0.f && ! act)
            {
                gateWheelAcc += io.MouseWheel;
                const int steps = static_cast<int>(gateWheelAcc);
                if (steps != 0)
                {
                    gateWheelAcc -= static_cast<float>(steps);
                    gateSetShape(hoverStep, shape[hoverStep] + steps);
                    shape[hoverStep] = gateShape(hoverStep);
                    wheelEdit = true;
                }
            }
            if (hoverStep >= 0)
                ImGui::SetMouseCursor(gateDragMode >= 2 || io.KeyShift ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_Hand);
        }

        // info text: the hovered step, or how to edit
        {
            char buf[160];
            if (hoverStep >= 0)
            {
                const int v = shape[hoverStep];
                const float f = GateEnvFraction(std::abs(v));
                char tb[32];
                if (std::fabs(tension[hoverStep]) < 0.005f)
                    std::snprintf(tb, sizeof(tb), "%s", tr("straight"));
                else
                    std::snprintf(tb, sizeof(tb), tr("curve %+.0f%%"), tension[hoverStep] * 100.f);
                const bool tiedNow = ((tieMask >> hoverStep) & 1u) || (hoverStep > 0 && ((tieMask >> (hoverStep - 1)) & 1u));
                if (v == 0)
                    std::snprintf(buf, sizeof(buf), tr("STEP %d  \xc2\xb7  %s%s  \xc2\xb7  no envelope (wheel to add)"), hoverStep + 1,
                                  tr(((m >> hoverStep) & 1u) ? "OPEN" : "MUTED"), tr(tiedNow ? ", TIED" : ""));
                else
                    std::snprintf(buf, sizeof(buf), tr("STEP %d  \xc2\xb7  %s %.0f%% = %.1f ms  \xc2\xb7  %s"), hoverStep + 1,
                                  tr(v > 0 ? "ATTACK" : "DECAY"), f * 100.f, f * gateStepMs(n), tb);
            }
            else
            {
                char rate[16];
                subdivInfo(limit<int>(static_cast<int>(pv[LVC_SUBDIV] + 0.5f), 0, 6), rate, sizeof(rate));
                std::snprintf(buf, sizeof(buf), tr("%d STEPS  \xc2\xb7  %s%s  \xc2\xb7  click: open / mute  \xc2\xb7  drag: tie  \xc2\xb7  "
                              "wheel / right-drag: attack up, decay down  \xc2\xb7  shift+drag: curve"), n, rate, tr(random ? "  \xc2\xb7  RANDOM" : ""));
            }
            const float room = toolsLeft - 8.f * s - x0;
            if (room > 30.f * s)
                text(dl, fSmall, ImVec2(x0, hy + hh * 0.5f - fs(fSmall) * 0.5f - 0.5f * s),
                     U32(hoverStep >= 0 ? P.text : (random ? P.textDim : gc)), fitText(fSmall, buf, room).c_str());
        }

        // playhead: position inside the bar (only while the phrase runs on this grid)
        float barPos = -1.f;
        if (vis != nullptr && phrase.numBlocks > 0 && phrase.subdiv == n && ! dryNow)
        {
            const float up = vis->unitPos.load(std::memory_order_relaxed);
            barPos = std::fmod(std::max(0.f, up), static_cast<float>(n));
        }
        const int playing = barPos >= 0.f ? std::min(n - 1, static_cast<int>(barPos)) : -1;
        const float duty = limit<float>(pv[LVC_DUTY], 0.f, 1.f);
        const float dim = dryNow ? 0.4f : 1.f;
        const float fillAl = 0.25f * dim; // only the area under the automation is tinted
        const float lineAl = 1.00f * dim;
        const int perBeat = std::max(1, n / 4);
        const bool beatsEven = n % 4 == 0;
        const float rr = std::min(4.f * s, cw * 0.3f);

        // tied steps (drawn by dragging) are one slice: one block, one gradient, no gaps
        bool open[LVC_GATE_MAX_STEPS], tied[LVC_GATE_MAX_STEPS];
        for (int st = 0; st < n; ++st) open[st] = ((m >> st) & 1u) != 0;
        for (int st = 0; st < n; ++st) tied[st] = st + 1 < n && open[st] && open[st + 1] && ((tieMask >> st) & 1u) != 0;
        auto cellA = [&](int st) { return ImVec2(x0 + st * cw + ((st > 0 && tied[st - 1]) ? 0.f : gap * 0.5f), gy0); };
        auto cellB = [&](int st) { return ImVec2(x0 + (st + 1) * cw - (tied[st] ? 0.f : gap * 0.5f), gy1); };

        for (int st = 0; st < n; )
        {
            // a run: one step, or open steps tied together
            int end = st;
            while (tied[end]) ++end;
            const ImVec2 ra = cellA(st), rb = cellB(end);
            const bool beat = beatsEven ? st % perBeat == 0 : (st * 4) % n == 0;
            // Open steps have no cell fill: the area above the envelope is transparent, so the dark/light
            // inset shows through. Muted steps keep a faint track so their slots remain readable.
            if (! open[st])
                dl->AddRectFilled(ra, rb, U32(P.track, beat ? 1.6f : 1.f), rr);

            if (open[st])
            {
                // one full-spectrum sweep across the whole run; each step's envelope cuts its part of it
                const float runW = std::max(1.f, rb.x - ra.x);
                auto gradT = [&](float x) { return limit<float>((x - ra.x) / runW, 0.f, 1.f); };
                auto colAt = [&](float x) { return withA(P.grad(gradT(x)), fillAl); };
                auto lineAt = [&](float x, float alpha) { return withA(P.grad(gradT(x)), alpha); };
                const float coreTh = std::max(1.f, 1.5f * s);
                auto bloomLine = [&](ImVec2 p0, ImVec2 p1, float mul = 1.f)
                {
                    const float xm = (p0.x + p1.x) * 0.5f;
                    dl->AddLine(p0, p1, U32(lineAt(xm, 0.08f * lineAl * mul)), coreTh + 6.f * s);
                    dl->AddLine(p0, p1, U32(lineAt(xm, 0.18f * lineAl * mul)), coreTh + 3.f * s);
                    dl->AddLine(p0, p1, U32(lineAt(xm, lineAl * mul)), coreTh);
                };
                bool anyShaped = false;
                for (int k = st; k <= end; ++k) anyShaped = anyShaped || shape[k] != 0;
                // the slice ends after the gate length of its last step
                const ImVec2 la = cellA(end), lb = cellB(end);
                const float gateEnd = la.x + std::max(3.f * s, (lb.x - la.x) * duty);
                if (! anyShaped)
                {
                    const ImVec2 fb(gateEnd, rb.y);
                    gradRectTheme(dl, ra, fb, rr, fillAl);
                    // with no attack/decay the automation is a square wave: keep its top edge visible
                    const ImVec2 topB(fb.x, ra.y);
                    bloomLine(ImVec2(ra.x, ra.y), topB);
                    bloomLine(topB, fb, 0.7f);
                }
                else
                {
                    for (int k = st; k <= end; ++k)
                    {
                        const ImVec2 ca = cellA(k), cb = cellB(k);
                        const float gw = k < end ? (cb.x - ca.x) : std::max(3.f * s, (cb.x - ca.x) * duty);
                        if (shape[k] == 0)
                        {
                            const ImVec2 flatB(ca.x + gw, cb.y), flatTopB(flatB.x, cb.y - H);
                            dl->AddRectFilledMultiColor(ca, flatB, U32(colAt(ca.x)), U32(colAt(flatB.x)),
                                                        U32(colAt(flatB.x)), U32(colAt(ca.x)));
                            bloomLine(ImVec2(ca.x, cb.y - H), flatTopB);
                            bloomLine(flatTopB, flatB, 0.7f);
                            continue;
                        }
                        const float fa = shape[k] > 0 ? GateEnvFraction(shape[k]) : 0.f;
                        const float fd = shape[k] < 0 ? GateEnvFraction(-shape[k]) : 0.f;
                        // the step's own part of the gate (a step tied on into the next is open to its end)
                        const float tEnd = k < end ? 1.f : duty;
                        // one seamless mesh under the curve, coloured by the run's gradient
                        const int K = std::max(4, std::min(40, static_cast<int>(gw / (1.5f * s))));
                        ImVec2 pts[41];
                        float xs[41], ys[41], yb[41];
                        ImU32 cs[41];
                        for (int q = 0; q <= K; ++q)
                        {
                            const float xq = ca.x + gw * q / K;
                            pts[q] = ImVec2(xq, cb.y - H * GateEnvelope(tEnd * q / K, fa, fd, tension[k]));
                            xs[q] = xq; ys[q] = pts[q].y; yb[q] = cb.y; cs[q] = U32(colAt(xq));
                        }
                        fillBand(dl, xs, ys, yb, cs, K + 1);
                        // gradient automation line with a soft bloom around it
                        for (int q = 0; q < K; ++q)
                            bloomLine(pts[q], pts[q + 1]);
                    }
                }
                if (duty < 0.98f || anyShaped)
                    dl->AddRect(ra, rb, U32(P.a, 0.3f * dim), rr, 0, 1.f); // the whole slice behind a short gate
            }
            else if (shape[st] != 0)
            {
                // muted step: its envelope stays visible as a faint outline (it comes back when opened)
                const float fa = shape[st] > 0 ? GateEnvFraction(shape[st]) : 0.f;
                const float fd = shape[st] < 0 ? GateEnvFraction(-shape[st]) : 0.f;
                ImVec2 pts[17];
                for (int q = 0; q <= 16; ++q)
                    pts[q] = ImVec2(ra.x + (rb.x - ra.x) * q / 16.f, rb.y - H * GateEnvelope(q / 16.f, fa, fd, tension[st]));
                dl->AddPolyline(pts, 17, U32(P.textFaint, 0.6f), 0, 1.f);
            }
            st = end + 1;
        }

        // per-step marks on top: playing, hovered, ruler
        for (int st = 0; st < n; ++st)
        {
            const ImVec2 ca = cellA(st), cb = cellB(st);
            // the playhead dot is the only position marker; no selected-cell outline or rectangular glow
            if (st == hoverStep && st != playing)
            {
                dl->AddRectFilled(ca, cb, U32(P.text, 0.06f), rr);
                dl->AddRect(ca, cb, U32(P.text, 0.55f), rr, 0, 1.f * s);
            }
            const bool beat = beatsEven ? st % perBeat == 0 : (st * 4) % n == 0;
            const float rx = x0 + (st + 0.5f) * cw;
            if (beat)
            {
                char bn[8];
                std::snprintf(bn, sizeof(bn), "%d", beatsEven ? st / perBeat + 1 : st + 1);
                textCentered(dl, fSmall, ImVec2(rx, gy1 + rulerH * 0.5f + 2.f * s), U32(st == playing ? P.text : P.textDim), bn);
            }
            else if (cw > 10.f * s)
                dl->AddCircleFilled(ImVec2(rx, gy1 + rulerH * 0.5f + 2.f * s), 1.3f * s, U32(P.textFaint, 0.8f), 8);
        }

        // the playhead is a glowing point on the automation, not a full line across the steps
        if (playing >= 0 && open[playing])
        {
            int runStart = playing, runEnd = playing;
            while (runStart > 0 && tied[runStart - 1]) --runStart;
            while (runEnd + 1 < n && tied[runEnd]) ++runEnd;

            const ImVec2 ca = cellA(playing), cb = cellB(playing);
            const float gw = playing < runEnd ? (cb.x - ca.x) : std::max(3.f * s, (cb.x - ca.x) * duty);
            const float u = limit<float>(barPos - playing, 0.f, 1.f);
            const float fa = shape[playing] > 0 ? GateEnvFraction(shape[playing]) : 0.f;
            const float fd = shape[playing] < 0 ? GateEnvFraction(-shape[playing]) : 0.f;
            const float envT = (playing < runEnd ? 1.f : duty) * u;
            const ImVec2 dot(ca.x + gw * u, cb.y - H * GateEnvelope(envT, fa, fd, tension[playing]));
            const ImVec2 runA = cellA(runStart), runB = cellB(runEnd);
            const float t = limit<float>((dot.x - runA.x) / std::max(1.f, runB.x - runA.x), 0.f, 1.f);
            const ImVec4 dotCol = P.grad(t);
            dl->AddCircleFilled(dot, 12.f * s, U32(dotCol, 0.06f), 24);
            dl->AddCircleFilled(dot, 8.f * s, U32(dotCol, 0.13f), 24);
            dl->AddCircleFilled(dot, 5.f * s, U32(dotCol, 0.30f), 20);
            dl->AddCircleFilled(dot, 3.f * s, U32(dotCol, 1.00f), 16);
            dl->AddCircleFilled(dot, 1.1f * s, U32(P.text, 0.95f), 12);
        }

        if (dryNow)
        {
            const char* msg = "DRY  \xc2\xb7  waiting for the fill";
            const ImVec2 ts = textSize(fBold, msg);
            const ImVec2 c((x0 + x1) * 0.5f, (gy0 + gy1) * 0.5f);
            dl->AddRectFilled(ImVec2(c.x - ts.x * 0.5f - 12.f * s, c.y - ts.y * 0.5f - 6.f * s),
                              ImVec2(c.x + ts.x * 0.5f + 12.f * s, c.y + ts.y * 0.5f + 6.f * s), U32(P.inset, 0.92f), 8.f * s);
            textCentered(dl, fBold, c, U32(P.textDim), msg);
        }
    }

    // monitor detail for a gate bar: open steps filled (width = duty), muted ones empty
    void drawGateSteps(ImDrawList* dl, const LiveCutVis::Block& blk, int rep, ImVec2 a, ImVec2 b)
    {
        const int n = std::max(1, static_cast<int>(blk.numCuts));
        const float cw = (b.x - a.x) / n;
        for (int ci = 0; ci < n; ++ci)
        {
            const int gi = blk.firstCut + ci;
            if (gi < 0 || gi >= phrase.numCuts)
                break;
            const LiveCutVis::Cut& c = phrase.cuts[gi];
            const ImVec2 ca(a.x + ci * cw + 1.f * s, a.y), cb(a.x + (ci + 1) * cw - 1.f * s, b.y);
            dl->AddRectFilled(ca, cb, U32(P.track), 3.f * s);
            if (c.duty > 0.f)
            {
                const ImVec2 fb(ca.x + std::max(2.f * s, (cb.x - ca.x) * std::min(1.f, c.duty)), cb.y);
                const float al = ci == rep ? 1.f : (ci < rep ? 0.65f : 0.4f);
                gradRectTheme(dl, ca, fb, 3.f * s, al);
                if (ci == rep)
                    glow(dl, ca, fb, P.b, 3.f * s, 1.3f);
            }
            if (ci == rep)
                dl->AddRect(ca, cb, U32(P.text), 3.f * s, 0, 1.5f * s);
        }
    }

    // ---- algorithm monitor: what the cutter decided, block by block ----

    ImVec4 kindColor(int kind, int info0 = 0) const
    {
        switch (kind)
        {
        case kBlockNormal:      return P.a;
        case kBlockStutter:     return P.c;
        case kBlockStraight:    return mix(P.textDim, P.a, 0.25f);
        case kBlockRoll:        return P.b;
        case kBlockAccel:       return P.c;
        case kBlockRitard:      return P.rec;
        case kBlockQuavers:     return P.a;
        case kBlockSemiquavers: return P.b;
        case kBlockFill:        return P.c;
        case kBlockEuclid:      return P.b;
        case kBlockRatchet:     return P.grad(std::min(1.f, std::log2(static_cast<float>(std::max(1, info0))) / 4.f));
        case kBlockGate:        return P.b;
        default:                return P.textDim;
        }
    }

    void blockDescription(const LiveCutVis::Block& blk, char* buf, size_t sz) const
    {
        switch (blk.kind)
        {
        case kBlockNormal:      std::snprintf(buf, sz, tr("%d-UNIT CUT  x%d"), blk.info[0], blk.info[1]); break;
        case kBlockStutter:     std::snprintf(buf, sz, tr("STUTTER 1/%d UNIT  x%d"), blk.info[0], blk.info[1]); break;
        case kBlockStraight:    std::snprintf(buf, sz, tr("STRAIGHT  %d UNIT%s"), blk.units, blk.units == 1 ? "" : "S"); break;
        case kBlockRoll:        std::snprintf(buf, sz, tr("ROLL  x%d"), blk.info[0]); break;
        case kBlockAccel:       std::snprintf(buf, sz, tr("ACCEL ROLL  x%d"), blk.info[0]); break;
        case kBlockRitard:      std::snprintf(buf, sz, tr("RITARD ROLL  x%d"), blk.info[0]); break;
        case kBlockQuavers:     std::snprintf(buf, sz, trn("%d QUAVER%s", blk.info[0]), blk.info[0], blk.info[0] == 1 ? "" : "S"); break;
        case kBlockSemiquavers: std::snprintf(buf, sz, tr("%d SEMIQUAVERS"), blk.info[0]); break;
        case kBlockFill:        std::snprintf(buf, sz, tr("FILL #%d  %d/%d"), blk.info[0] + 1, blk.info[1] + 1, blk.info[2]); break;
        case kBlockEuclid:      std::snprintf(buf, sz, "E(%d,%d)  ROT %d", blk.info[0], blk.info[1], blk.info[2]); break;
        case kBlockRatchet:     std::snprintf(buf, sz, tr("x%d PER BEAT"), blk.info[0]); break;
        case kBlockGate:
        {
            // counted from the cuts: drawn edits change the bar while it plays
            int open = 0;
            for (int ci = 0; ci < blk.numCuts; ++ci)
            {
                const int gi = blk.firstCut + ci;
                if (gi >= 0 && gi < phrase.numCuts && phrase.cuts[gi].duty > 0.f)
                    ++open;
            }
            std::snprintf(buf, sz, tr("%s  %d/%d OPEN"), tr(blk.info[2] ? "PATTERN" : "RANDOM"), open, blk.numCuts);
            break;
        }
        default:                std::snprintf(buf, sz, "-"); break;
        }
        // SHORTEST CUT may have merged the algorithm's cuts: show what is actually played
        int planned = 0;
        switch (blk.kind)
        {
        case kBlockNormal: case kBlockStutter: planned = blk.info[1]; break;
        case kBlockRoll: case kBlockAccel: case kBlockRitard: case kBlockSemiquavers: case kBlockRatchet: planned = blk.info[0]; break;
        default: break;
        }
        if (planned > blk.numCuts && blk.numCuts > 0)
        {
            const size_t len = std::strlen(buf);
            std::snprintf(buf + len, sz - len, " > %d", blk.numCuts);
        }
    }

    void drawAlgoMonitor(ImDrawList* dl, ImVec2 a, ImVec2 b, int algo)
    {
        inset(dl, a, b, 9.f * s);
        const float pad = 8.f * s;
        const float x0 = a.x + pad, x1 = b.x - pad, w = x1 - x0;
        float y = a.y + 6.f * s;

        text(dl, fSmall, ImVec2(x0, y), U32(P.textFaint), "LIVE");
        if (vis == nullptr)
        {
            textCentered(dl, fSmall, (a + b) * 0.5f, U32(P.textFaint), "unavailable in this host");
            return;
        }

        const int curBlock = vis->currentBlock.load(std::memory_order_relaxed);
        const int rep = vis->cutRepeat.load(std::memory_order_relaxed);
        const float unitPos = vis->unitPos.load(std::memory_order_relaxed);
        const int total = std::max(1, phrase.totalUnits);
        const int subdiv = std::max(1, phrase.subdiv);
        const bool haveBlock = curBlock >= 0 && curBlock < phrase.numBlocks;
        const LiveCutVis::Block* cb = haveBlock ? &phrase.blocks[curBlock] : nullptr;

        // readout of the current decision
        {
            char buf[64];
            if (cb != nullptr)
                blockDescription(*cb, buf, sizeof(buf));
            else
                std::snprintf(buf, sizeof(buf), "waiting for a phrase");
            textRight(dl, fBold, ImVec2(x1, y - 1.f * s), U32(cb != nullptr ? kindColor(cb->kind, cb->info[0]) : P.textFaint), buf);
        }
        y += fs(fSmall) + 8.f * s;

        // ---- phrase timeline: one segment per block, coloured by decision ----
        const bool ratchet = algo == kAlgoRatchet;
        const float th = ratchet ? 26.f * s : 16.f * s;
        const float uw = w / total;
        dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + th), U32(P.track), 3.f * s);

        if (algo == kAlgoCutProc11)
        {
            // stutters can only start in the last AREA bars of the phrase
            const float zone = std::min(static_cast<float>(total), pv[LVC_AREA] * subdiv);
            if (zone > 0.f)
            {
                const float zx = x0 + (total - zone) * uw;
                dl->PushClipRect(ImVec2(zx, y), ImVec2(x1, y + th), true);
                for (float hx = zx - th; hx < x1; hx += 5.f * s)
                    dl->AddLine(ImVec2(hx, y + th), ImVec2(hx + th, y), U32(P.c, 0.35f), 1.f);
                dl->PopClipRect();
                dl->AddLine(ImVec2(zx, y - 3.f * s), ImVec2(zx, y + th + 3.f * s), U32(P.c, 0.8f), 1.f);
            }
        }
        if (ratchet)
        {
            // planned build-up (faint) behind the actual blocks
            static const int options[8] = { 1, 2, 3, 4, 6, 8, 12, 16 };
            const double exponent = 3.0 + (0.35 - 3.0) * pv[LVC_RACURVE];
            const int steps = std::max(1, total / std::max(1, subdiv / 4));
            for (int i = 0; i < steps; ++i)
            {
                const double prog = i / double(steps);
                int idx = static_cast<int>(pv[LVC_RAINTENSITY] * std::pow(prog, exponent) * 7.0 + 0.5);
                if (i == steps - 1)
                    idx = std::max(static_cast<int>(pv[LVC_RAINTENSITY] * 7.0 + 0.5), pv[LVC_RAINTENSITY] > 0.f ? 1 : 0);
                const float t = std::log2(static_cast<float>(options[std::min(7, idx)])) / 4.f;
                const float bh = th * (0.15f + 0.85f * t);
                dl->AddRectFilled(ImVec2(x0 + i * w / steps + 1.f * s, y + th - bh), ImVec2(x0 + (i + 1) * w / steps - 1.f * s, y + th),
                                  U32(P.text, 0.07f), 2.f * s);
            }
        }

        for (int bi = 0; bi < phrase.numBlocks; ++bi)
        {
            const LiveCutVis::Block& blk = phrase.blocks[bi];
            const float bx0 = x0 + blk.startUnit * uw, bx1 = x0 + (blk.startUnit + blk.units) * uw;
            const ImVec4 kc = kindColor(blk.kind, blk.info[0]);
            const bool isCur = bi == curBlock;
            float top = y;
            if (ratchet && blk.kind == kBlockRatchet)
                top = y + th - th * (0.15f + 0.85f * std::min(1.f, std::log2(static_cast<float>(std::max(1, static_cast<int>(blk.info[0])))) / 4.f));
            dl->AddRectFilled(ImVec2(bx0 + 0.75f * s, top), ImVec2(std::max(bx0 + 1.5f * s, bx1 - 0.75f * s), y + th),
                              U32(kc, isCur ? 1.f : 0.55f), 3.f * s);
            if (isCur)
                dl->AddRect(ImVec2(bx0 + 0.75f * s, top - 1.f * s), ImVec2(bx1 - 0.75f * s, y + th + 1.f * s), U32(P.text), 3.f * s, 0, 1.5f * s);
        }
        if (phrase.numBlocks > 0)
        {
            const float px = x0 + std::min(1.f, unitPos / total) * w;
            dl->AddLine(ImVec2(px, y - 3.f * s), ImVec2(px, y + th + 3.f * s), U32(P.text), 1.5f * s);
        }
        y += th + 10.f * s;

        // ---- current block in detail ----
        const float detailH = std::min(34.f * s, b.y - y - fs(fSmall) - 14.f * s);
        if (cb != nullptr && detailH > 12.f * s)
        {
            if (cb->kind == kBlockGate)
                drawGateSteps(dl, *cb, rep, ImVec2(x0, y), ImVec2(x1, y + detailH));
            else if (cb->kind == kBlockEuclid || cb->kind == kBlockStraight)
                drawEuclidSteps(dl, *cb, rep, ImVec2(x0, y), ImVec2(x1, y + detailH));
            else
                drawBlockCuts(dl, *cb, rep, ImVec2(x0, y), ImVec2(x1, y + detailH));
            y += detailH + 8.f * s;
        }

        // ---- legend ----
        if (y + fs(fSmall) < b.y - 4.f * s)
        {
            static const int legends[kAlgoCount][4] = {
                { kBlockNormal, kBlockStutter, -1, -1 },
                { kBlockStraight, kBlockRoll, kBlockAccel, kBlockRitard },
                { kBlockQuavers, kBlockSemiquavers, kBlockFill, -1 },
                { kBlockStraight, kBlockEuclid, -1, -1 },
                { kBlockRatchet, -1, -1, -1 },
                { kBlockGate, -1, -1, -1 },
            };
            static const char* const names[kNumBlockKinds] = {
                "CUT", "STUTTER", "STRAIGHT", "ROLL", "ACCEL", "RITARD", "QUAVERS", "SEMIQ.", "FILL", "EUCLID", "RATCHET", "GATE BAR"
            };
            float lx = x0;
            const float ly = b.y - 6.f * s - fs(fSmall);
            for (int k = 0; k < 4; ++k)
            {
                const int kind = legends[algo][k];
                if (kind < 0)
                    break;
                const ImVec4 kc = kind == kBlockRatchet ? P.grad(0.6f) : kindColor(kind);
                dl->AddCircleFilled(ImVec2(lx + 3.f * s, ly + fs(fSmall) * 0.5f + 1.f * s), 3.f * s, U32(kc), 12);
                text(dl, fSmall, ImVec2(lx + 9.f * s, ly), U32(P.textDim), names[kind]);
                lx += textSize(fSmall, names[kind]).x + 20.f * s;
            }
            if (algo == kAlgoCutProc11)
            {
                dl->AddLine(ImVec2(lx, ly + 2.f * s), ImVec2(lx + 6.f * s, ly + fs(fSmall)), U32(P.c, 0.8f), 1.f);
                text(dl, fSmall, ImVec2(lx + 10.f * s, ly), U32(P.textDim), "ZONE");
            }
        }
    }

    // the cuts of a block as boxes (width = length, fill = duty), the playing one highlighted
    void drawBlockCuts(ImDrawList* dl, const LiveCutVis::Block& blk, int rep, ImVec2 a, ImVec2 b)
    {
        float totalUnits = 0.f;
        for (int ci = 0; ci < blk.numCuts; ++ci)
        {
            const int gi = blk.firstCut + ci;
            if (gi >= 0 && gi < phrase.numCuts)
                totalUnits += phrase.cuts[gi].units;
        }
        if (totalUnits <= 0.f)
            return;
        const float w = b.x - a.x;
        const ImVec4 kc = kindColor(blk.kind, blk.info[0]);
        float x = a.x;
        for (int ci = 0; ci < blk.numCuts; ++ci)
        {
            const int gi = blk.firstCut + ci;
            if (gi < 0 || gi >= phrase.numCuts)
                break;
            const LiveCutVis::Cut& c = phrase.cuts[gi];
            const float cw = c.units / totalUnits * w;
            const float inner = std::min(1.5f * s, cw * 0.2f);
            const bool isCur = ci == rep;
            const float al = isCur ? 1.f : (ci < rep ? 0.6f : 0.25f);
            const float h = (b.y - a.y) * (0.45f + 0.55f * std::min(1.f, c.amp));
            const float y0 = b.y - h;
            const float dx = x + std::max(1.f, cw * std::min(1.f, c.duty));
            dl->AddRectFilled(ImVec2(x + inner, y0), ImVec2(std::max(x + inner + 1.f, dx - inner), b.y), U32(kc, al), 2.f * s);
            if (isCur)
            {
                glow(dl, ImVec2(x + inner, y0), ImVec2(x + cw - inner, b.y), kc, 2.f * s, 1.2f);
                dl->AddRect(ImVec2(x + inner, y0), ImVec2(x + cw - inner, b.y), U32(P.text), 2.f * s, 0, 1.5f * s);
            }
            x += cw;
        }
    }

    // euclid: the block's steps, hits filled, the playing hit glowing and the slice it replays marked
    void drawEuclidSteps(ImDrawList* dl, const LiveCutVis::Block& blk, int rep, ImVec2 a, ImVec2 b)
    {
        const int n = std::max(1, static_cast<int>(blk.units));
        const float cw = (b.x - a.x) / n;
        const float arcH = 9.f * s;
        const float y0 = a.y + arcH, y1 = b.y;
        // hits from the cut lengths
        std::vector<int> hits;
        std::vector<int> sources;
        float pos = 0.f;
        for (int ci = 0; ci < blk.numCuts; ++ci)
        {
            const int gi = blk.firstCut + ci;
            if (gi < 0 || gi >= phrase.numCuts)
                break;
            hits.push_back(static_cast<int>(pos + 0.5f));
            sources.push_back(static_cast<int>(phrase.cuts[gi].offset + 0.5f));
            pos += phrase.cuts[gi].units;
        }
        for (int i = 0; i < n; ++i)
        {
            const ImVec2 ca(a.x + i * cw + 1.f * s, y0), cbb(a.x + (i + 1) * cw - 1.f * s, y1);
            bool isHit = false;
            for (int hpos : hits) isHit = isHit || hpos == i;
            if (isHit)
                gradRectTheme(dl, ca, cbb, 3.f * s, 0.55f);
            else
                dl->AddRectFilled(ca, cbb, U32(P.track), 3.f * s);
        }
        if (rep >= 0 && rep < static_cast<int>(hits.size()))
        {
            const int h = hits[rep], src = sources[rep];
            const ImVec2 ca(a.x + h * cw + 1.f * s, y0), cbb(a.x + (h + 1) * cw - 1.f * s, y1);
            glow(dl, ca, cbb, P.grad(0.5f), 3.f * s, 1.4f);
            gradRectTheme(dl, ca, cbb, 3.f * s);
            dl->AddRect(ca, cbb, U32(P.text), 3.f * s, 0, 1.5f * s);
            // the slice being replayed
            const ImVec2 sa(a.x + src * cw + 1.f * s, y0), sb(a.x + (src + 1) * cw - 1.f * s, y1);
            dl->AddRect(sa, sb, U32(P.c), 3.f * s, 0, 2.f * s);
            if (src != h)
            {
                // arc from the source slice to the playing hit
                const float xs = (sa.x + sb.x) * 0.5f, xh = (ca.x + cbb.x) * 0.5f;
                ImVec2 pts[12];
                for (int k = 0; k < 12; ++k)
                {
                    const float t = k / 11.f;
                    pts[k] = ImVec2(xs + (xh - xs) * t, y0 - 1.f * s - std::sin(t * IM_PI) * (arcH - 2.f * s));
                }
                dl->AddPolyline(pts, 12, U32(P.c), 0, 1.5f * s);
                dl->AddTriangleFilled(ImVec2(xh, y0 - 0.5f * s), ImVec2(xh - 3.f * s, y0 - 5.f * s), ImVec2(xh + 3.f * s, y0 - 5.f * s), U32(P.c));
            }
        }
    }

    void drawShapePanel(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        float y = panel(dl, a, b, "CUT SHAPE");
        if (panelDice(dl, "shapedice", a, b))
            randomize(kDiceShape);
        const float x0 = a.x + 16.f * s, x1 = b.x - 16.f * s;
        const float w = x1 - x0;

        // the three random ranges form one compact row instead of three full-width rows
        const float cw3 = w / 3.f, rr = 12.f * s;
        text(dl, fSmall, ImVec2(x0, y), U32(P.textDim), "PER-SLICE RANGES");
        y += fs(fSmall) + 4.f * s;
        rangeKnob(dl, LVC_MINAMP, LVC_MAXAMP, "AMP", ImVec2(x0, y), cw3, false, true, rr, true);
        rangeKnob(dl, LVC_MINPAN, LVC_MAXPAN, "PAN", ImVec2(x0 + cw3, y), cw3, true, true, rr, true);
        rangeKnob(dl, LVC_MINPITCH, LVC_MAXPITCH, "PITCH", ImVec2(x0 + cw3 * 2.f, y), cw3, true, true, rr, true);
        y += rr * 2.f + 13.f * s + fs(fSmall) * 1.7f + 7.f * s;

        text(dl, fSmall, ImVec2(x0, y), U32(P.textDim), "SLICE SHAPE");
        y += fs(fSmall) + 6.f * s;

        // 2 x 2 grid: size the knobs from the space that is left, so no gap is wasted
        const float cw2 = w * 0.5f;
        const float gridTop = y, gridBot = b.y - 12.f * s;
        const float rowH = (gridBot - gridTop) * 0.5f;
        const float r = std::max(14.f * s, std::min(cw2 * 0.5f - 8.f * s, rowH * 0.5f - 22.f * s));
        static const uint32_t idx[4] = { LVC_DUTY, LVC_FILLDUTY, LVC_FADE, LVC_SEED };
        static const char* const lbl[4] = { "DUTY", "FILL DUTY", "FADE", "SEED" };
        for (int k = 0; k < 4; ++k)
        {
            const float cx = x0 + cw2 * (k % 2 + 0.5f);
            const float cy = gridTop + rowH * (k / 2) + (rowH - 2.f * r - 32.f * s) * 0.5f + r;
            knob(dl, idx[k], lbl[k], ImVec2(cx, cy), r, true, false, cw2);
        }
    }

    void fxHeader(ImDrawList* dl, float x0, float x1, float y, const char* title, int toggleParam)
    {
        const bool on = toggleParam < 0 || pv[toggleParam] > 0.5f;
        text(dl, fBold, ImVec2(x0, y + 2.f * s), on ? U32(P.text) : U32(P.textDim), title);
        if (toggleParam >= 0)
            toggle(dl, static_cast<uint32_t>(toggleParam), ImVec2(x1 - 38.f * s, y));
    }

    // Filter, crusher and delay each have their own panel, in signal-flow order. Their per-slice values are drawn at
    // random inside the ranges set here.

    // The newest scope column: the panel insets show exactly the value of the slice playing now.
    void readFxScope(float& bits, float& rate, float& lp, float& hp) const
    {
        bits = 32.f; rate = 44100.f; lp = 20000.f; hp = 20.f;
        if (vis == nullptr)
            return;
        const uint32_t wr = vis->scopeWrite.load(std::memory_order_acquire);
        if (wr == 0)
            return;
        const uint32_t idx = (wr - 1u) % static_cast<uint32_t>(LiveCutVis::kScopeColumns);
        bits = std::max(1.f, std::min(32.f, vis->scopeBits[idx]));
        rate = std::max(441.f, std::min(44100.f, vis->scopeRate[idx]));
        lp   = std::max(20.f, std::min(20000.f, std::fabs(vis->scopeLP[idx])));
        hp   = std::max(20.f, std::min(20000.f, vis->scopeHP[idx]));
    }

    // Mini frequency-response plot: the same HP * LP shape (plus resonance bump) shown on the docs page,
    // drawn from the cutoffs of the slice that is actually playing.
    void drawFilterResponse(ImDrawList* dl, float x0, float x1, float y0, float y1, bool on)
    {
        const float alpha = on ? 1.f : 0.32f;
        inset(dl, ImVec2(x0, y0), ImVec2(x1, y1), 8.f * s);
        dl->PushClipRect(ImVec2(x0 + 1.f, y0 + 1.f), ImVec2(x1 - 1.f, y1 - 1.f), true);

        const float xL = x0 + 5.f * s, xR = x1 - 5.f * s;
        const float yT = y0 + 8.f * s, yB = y1 - 8.f * s;
        dl->AddLine(ImVec2(xL, (yT + yB) * 0.5f), ImVec2(xR, (yT + yB) * 0.5f), U32(P.textFaint, 0.28f * alpha), 1.f);

        const float kLog = std::log(1000.f);
        const float lp = std::log(std::max(20.f, std::min(20000.f, fxViewLP)) / 20.f) / kLog;
        const float hp = std::log(std::max(20.f, std::min(20000.f, fxViewHP)) / 20.f) / kLog;
        const float reso = std::max(0.f, std::min(1.f, pv[LVC_RESO]));

        ImVec2 pts[41];
        for (int i = 0; i <= 40; ++i)
        {
            const float u = i / 40.f;
            const float hpG = 1.f / (1.f + std::pow(hp / std::max(0.001f, u), 6.f));
            const float lpG = 1.f / (1.f + std::pow(u / std::max(0.001f, lp), 6.f));
            const float peak = 1.f + reso * 1.2f * std::exp(-std::pow((u - lp) * 25.f, 2.f));
            const float v = std::min(1.35f, hpG * lpG * peak);
            pts[i] = ImVec2(xL + (xR - xL) * u, yB - (yB - yT) * v / 1.35f);
        }
        dl->AddPolyline(pts, 41, U32(P.grad(0.5f), 0.14f * alpha), 0, 6.f * s);
        for (int i = 0; i < 40; ++i)
            dl->AddLine(pts[i], pts[i + 1], U32(P.grad(i / 40.f), 0.95f * alpha), std::max(1.f, 1.6f * s));
        dl->PopClipRect();
    }

    // Tiny oscilloscope from the docs: one cycle of a faint untouched sine behind the current quantised /
    // sample-held version, with a live bit-depth readout.
    void drawCrushScope(ImDrawList* dl, float x0, float x1, float y0, float y1, bool on)
    {
        const float alpha = on ? 1.f : 0.32f;
        inset(dl, ImVec2(x0, y0), ImVec2(x1, y1), 8.f * s);
        dl->PushClipRect(ImVec2(x0 + 1.f, y0 + 1.f), ImVec2(x1 - 1.f, y1 - 1.f), true);

        const float xL = x0 + 6.f * s, xR = x1 - 6.f * s;
        const float mid = (y0 + y1) * 0.5f, amp = (y1 - y0) * 0.5f - 12.f * s;
        dl->AddLine(ImVec2(xL, mid), ImVec2(xR, mid), U32(P.textFaint, 0.22f * alpha), 1.f);

        ImVec2 ref[49];
        for (int i = 0; i <= 48; ++i)
        {
            const float u = i / 48.f;
            ref[i] = ImVec2(xL + (xR - xL) * u, mid - std::sin(u * 2.f * IM_PI) * amp);
        }
        dl->AddPolyline(ref, 49, U32(P.textDim, 0.16f), 0, std::max(1.f, 1.f * s));

        const float bits = std::max(1.f, std::min(32.f, fxViewBits));
        const float levels = std::max(2.f, std::min(12.f, std::pow(2.f, std::min(bits, 16.f) / 4.f)));
        const float rn = std::log(std::max(441.f, std::min(44100.f, fxViewRate)) / 441.f) / std::log(100.f);
        const int points = std::max(4, std::min(38, static_cast<int>(8.f + 30.f * rn + 0.5f)));

        ImVec2 stair[80];
        float prevY = mid;
        int nPts = 1;
        stair[0] = ImVec2(xL, mid);
        for (int i = 1; i <= points; ++i)
        {
            const float u = static_cast<float>(i) / points;
            const float v = std::round(std::sin(u * 2.f * IM_PI) * levels) / levels;
            const float y = mid - v * amp;
            const float x = xL + (xR - xL) * u;
            stair[nPts++] = ImVec2(x, prevY);
            stair[nPts++] = ImVec2(x, y);
            prevY = y;
        }
        dl->AddPolyline(stair, nPts, U32(P.grad(0.5f), 0.13f * alpha), 0, 5.f * s);
        // same full-spectrum stroke as the filter response, one sweep across the cycle
        for (int i = 0; i < nPts - 1; ++i)
            dl->AddLine(stair[i], stair[i + 1], U32(P.grad(i / static_cast<float>(nPts - 1)), 0.95f * alpha),
                        std::max(1.f, 1.6f * s));

        char buf[24];
        std::snprintf(buf, sizeof(buf), "%.0f bit", bits);
        textRight(dl, fSmall, ImVec2(x1 - 6.f * s, y0 + 5.f * s), U32(P.textDim, alpha), buf);
        dl->PopClipRect();
    }

    void drawFilterPanel(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        const float top = panel(dl, a, b, "FILTER");
        if (panelDice(dl, "filterdice", a, b))
            randomize(kDiceFilter);
        const float x0 = a.x + 16.f * s, x1 = b.x - 16.f * s, w = x1 - x0;
        const bool on = pv[LVC_FILTER] > 0.5f;
        float y = top - 4.f * s;
        fxHeader(dl, x0, x1, y, "PER SLICE", LVC_FILTER);
        y += 30.f * s;
        const float cw2 = w * 0.5f, rr = 12.f * s;
        rangeKnob(dl, LVC_LPMIN, LVC_LPFREQ, "LOWPASS", ImVec2(x0, y), cw2, false, on, rr, true);
        rangeKnob(dl, LVC_HPFREQ, LVC_HPMAX, "HIGHPASS", ImVec2(x0 + cw2, y), cw2, false, on, rr, true);
        y += rr * 2.f + 13.f * s + fs(fSmall) * 1.7f + 10.f * s;
        // resonance and its new saturation control share the row above the response graph
        const float r = 14.f * s;
        knob(dl, LVC_RESO, "RESO", ImVec2(x0 + cw2 * 0.5f, y + r + 6.f * s), r, on, false, cw2);
        knob(dl, LVC_FILTERDRIVE, "DRIVE", ImVec2(x0 + cw2 * 1.5f, y + r + 6.f * s), r, on, false, cw2);
        if (ImGui::IsItemHovered())
            tooltip("Overdrive the signal before the filter. Low levels gain harmonics while full-scale peaks stay near their original level.");
        y += r * 2.f + 36.f * s;

        float bits = 0.f, rate = 0.f, lp = 0.f, hp = 0.f;
        readFxScope(bits, rate, lp, hp);
        fxViewLP += (lp - fxViewLP) * 0.3f;
        fxViewHP += (hp - fxViewHP) * 0.3f;
        const float ih = std::max(60.f * s, std::min(140.f * s, b.y - 14.f * s - y - 8.f * s));
        drawFilterResponse(dl, x0, x1, b.y - 14.f * s - ih, b.y - 14.f * s, on);
    }

    void drawCrusherPanel(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        const float top = panel(dl, a, b, "CRUSH");
        if (panelDice(dl, "crushdice", a, b))
            randomize(kDiceCrusher);
        const float x0 = a.x + 16.f * s, x1 = b.x - 16.f * s, w = x1 - x0;
        const bool on = pv[LVC_CRUSHER] > 0.5f;
        float y = top - 4.f * s;
        fxHeader(dl, x0, x1, y, "PER SLICE", LVC_CRUSHER);
        y += 30.f * s;
        const float cw2 = w * 0.5f, rr = 12.f * s;
        rangeKnob(dl, LVC_MINBITS, LVC_MAXBITS, "BITS", ImVec2(x0, y), cw2, false, on, rr, true);
        rangeKnob(dl, LVC_MINFREQ, LVC_MAXFREQ, "RATE", ImVec2(x0 + cw2, y), cw2, false, on, rr, true);
        y += rr * 2.f + 13.f * s + fs(fSmall) * 1.7f + 10.f * s;

        // post-processing: blend the crushed signal with the dry one, then tame its digital edges
        const float r = 14.f * s;
        knob(dl, LVC_CRUSHMIX, "MIX", ImVec2(x0 + cw2 * 0.5f, y + r + 6.f * s), r, on, false, cw2);
        if (ImGui::IsItemHovered())
            tooltip("Dry / wet balance of the crusher. 100 % is fully crushed.");
        knob(dl, LVC_CRUSHLP, "POST LP", ImVec2(x0 + cw2 * 1.5f, y + r + 6.f * s), r, on, false, cw2);
        if (ImGui::IsItemHovered())
            tooltip("Lowpass after the bit and sample-rate reduction. Fully open leaves the crusher untouched.");
        y += r * 2.f + 36.f * s;

        float bits = 0.f, rate = 0.f, lp = 0.f, hp = 0.f;
        readFxScope(bits, rate, lp, hp);
        fxViewBits += (bits - fxViewBits) * 0.35f;
        fxViewRate += (rate - fxViewRate) * 0.35f;
        const float ih = std::max(60.f * s, std::min(140.f * s, b.y - 14.f * s - y - 8.f * s));
        drawCrushScope(dl, x0, x1, b.y - 14.f * s - ih, b.y - 14.f * s, on);
    }

    // delay module, ECHO mode: stereo mode, time (note values or ms), feedback / mix / tone
    // delay TUNE uses the pitchmap's key / scale (its TUNE moves A4) for the note grid.

    // echo knob text when tuned: the note for pitched times (up to 50 ms = 20 Hz), the snapped time beyond that
    void tunedTimeText(float ms, char* buf, size_t n) const
    {
        int m = 69;
        const double sec = lvcTunedPeriod(ms * 0.001, chromaMask(), lvcTuneRefA4(pv[LVC_CHTUNE]), &m);
        if (sec <= 0.0505)
            noteName(m, buf, n);
        else if (sec < 1.0)
            std::snprintf(buf, n, "%.0f ms", sec * 1000.0);
        else
            std::snprintf(buf, n, "%.2f s", sec);
    }

    void drawEchoControls(ImDrawList* dl, float x0, float x1, float y, float bottom, bool on)
    {
        const float w = x1 - x0;
        static const char* const st[3] = { "MONO", "L / R", "PING" };
        segmented(dl, LVC_DLYSTEREO, st, 3, ImVec2(x0, y), ImVec2(x1, y + 22.f * s), on);
        if (ImGui::IsMouseHoveringRect(ImVec2(x0, y), ImVec2(x1, y + 22.f * s)))
            tooltip("Mono: same time on both sides  \xc2\xb7  L / R: own time per side  \xc2\xb7  Ping: repeats bounce between the sides");
        y += 24.f * s;

        // time: synced note values, free ms, or free ms tuned to the scale (SYNC and TUNE light one at a time)
        const bool sync = pv[LVC_DLYSYNC] > 0.5f;
        const bool tuned = ! sync && pv[LVC_DLYTUNE] > 0.5f;
        {
            const float pg = 5.f * s, pw = (w - pg) * 0.5f;
            if (pillButton(dl, "##dlysync", "SYNC", ImVec2(x0, y), ImVec2(x0 + pw, y + 18.f * s), sync))
            {
                setParamGesture(LVC_DLYSYNC, sync ? 0.f : 1.f);
                commitUndo(true);
            }
            if (ImGui::IsItemHovered())
                tooltip(sync ? "Synced to the host tempo (note values): click for free time in ms"
                             : "Free time in ms: click to sync to the host tempo");
            if (pillButton(dl, "##dlytune", "TUNE", ImVec2(x1 - pw, y), ImVec2(x1, y + 18.f * s), tuned))
            {
                if (tuned)
                    setParamGesture(LVC_DLYTUNE, 0.f);
                else
                {
                    setParamGesture(LVC_DLYTUNE, 1.f);
                    setParamGesture(LVC_DLYSYNC, 0.f); // tuned times are free times
                }
                commitUndo(true);
            }
            if (ImGui::IsItemHovered())
                tooltip("Tune: the free times snap to notes of the pitchmap's key and scale (time = 1 / pitch).\n"
                        "Short times with high feedback ring at that note; set the scale in SPECTRAL PITCHMAP.");
        }
        y += 22.f * s;

        const bool stereo = static_cast<int>(pv[LVC_DLYSTEREO] + 0.5f) == 1;
        const bool sendRoute = pv[LVC_DLYROUTE] > 0.5f;
        const float cw3 = w / 3.f;

        // time knobs take the remaining height above the grouped feedback / amount / tone row
        const float bottomRowH = 64.f * s;
        const float timeTop = y, timeBot = bottom - 14.f * s - bottomRowH;
        const float timeH = std::max(56.f * s, timeBot - timeTop);
        const float r = std::max(13.f * s, std::min(cw3 * 0.5f - 4.f * s, timeH * 0.5f - 22.f * s));
        const float tcy = timeTop + (timeH - 2.f * r - 32.f * s) * 0.5f + r;
        const uint32_t il = sync ? LVC_DLYTIMEL : LVC_DLYMSL, ir = sync ? LVC_DLYTIMER : LVC_DLYMSR;
        char noteL[24] = "", noteR[24] = "";
        if (tuned)
        {
            tunedTimeText(pv[LVC_DLYMSL], noteL, sizeof(noteL));
            tunedTimeText(pv[LVC_DLYMSR], noteR, sizeof(noteR));
        }
        knob(dl, il, stereo ? "LEFT" : "TIME", ImVec2(x0 + cw3 * 0.5f, tcy), r, on, false, cw3, -1.f, tuned ? noteL : nullptr);
        knob(dl, ir, "RIGHT", ImVec2(x0 + cw3 * 1.5f, tcy), r, on && stereo, false, cw3, -1.f, tuned ? noteR : nullptr);
        y = timeBot;

        // feedback and amount are per-slice random ranges; TONE completes the group
        const float rr = 9.f * s, rt = 13.f * s;
        rangeKnob(dl, LVC_MINFEEDBACK, LVC_FEEDBACK, "FB", ImVec2(x0, y), cw3, false, on, rr, true);
        rangeKnob(dl, LVC_MINDLYMIX, LVC_DLYMIX, sendRoute ? "SEND" : "MIX", ImVec2(x0 + cw3, y), cw3, false, on, rr, true);
        knob(dl, LVC_DLYTONE, "TONE", ImVec2(x0 + cw3 * 2.5f, y + rt + 4.f * s), rt, on, false, cw3);
    }

    void drawDelayPanel(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        const float top = panel(dl, a, b, "DELAY");
        if (panelDice(dl, "combdice", a, b))
            randomize(kDiceComb);
        const float x0 = a.x + 16.f * s, x1 = b.x - 16.f * s, w = x1 - x0;
        const bool on = pv[LVC_COMB] > 0.5f;
        const bool echo = pv[LVC_DLYMODE] > 0.5f;
        const bool sendRoute = pv[LVC_DLYROUTE] > 0.5f;
        float y = top - 4.f * s;
        fxHeader(dl, x0, x1, y, echo ? "ON" : "PER SLICE", LVC_COMB);
        y += 30.f * s;
        // mode: the per-slice comb, or the synced stereo echo
        static const char* const modes[2] = { "COMB", "ECHO" };
        segmented(dl, LVC_DLYMODE, modes, 2, ImVec2(x0, y), ImVec2(x1, y + 22.f * s));
        y += 26.f * s;
        // route: INSERT puts the delay in the slice path (AMOUNT = dry/wet); SEND adds a parallel tail
        static const char* const routes[2] = { "INSERT", "SEND" };
        segmented(dl, LVC_DLYROUTE, routes, 2, ImVec2(x0, y), ImVec2(x1, y + 22.f * s), on);
        if (ImGui::IsMouseHoveringRect(ImVec2(x0, y), ImVec2(x1, y + 22.f * s)))
            tooltip(sendRoute ? "SEND: the delay runs in parallel and its tail rings after the slice. AMOUNT sets the send level."
                              : "INSERT: the delay replaces the slice signal. AMOUNT sets the dry / wet balance.");
        y += 26.f * s;
        if (echo)
        {
            drawEchoControls(dl, x0, x1, y, b.y, on);
            return;
        }
        // comb delay: feed-forward or feedback
        const bool tuned = pv[LVC_DLYTUNE] > 0.5f;
        text(dl, fSmall, ImVec2(x0, y + 2.f * s), U32(P.textDim, on ? 1.f : 0.6f), "TYPE");
        static const char* const types[2] = { "FF", "FB" };
        const float tuneW = std::max(textSize(fBold, "TUNE").x + 16.f * s, w * 0.36f);
        segmented(dl, LVC_TYPE, types, 2, ImVec2(x0, y + 16.f * s), ImVec2(x1 - tuneW - 6.f * s, y + 40.f * s), on);
        if (pillButton(dl, "##combtune", "TUNE", ImVec2(x1 - tuneW, y + 16.f * s), ImVec2(x1, y + 40.f * s), tuned))
        {
            setParamGesture(LVC_DLYTUNE, tuned ? 0.f : 1.f);
            commitUndo(true);
        }
        if (ImGui::IsItemHovered())
            tooltip("Tune: each slice's comb delay snaps to a note of the pitchmap's key and scale,\n"
                    "so the comb rings in key (FB rings the most). Set the scale in SPECTRAL PITCHMAP.");
        y += 52.f * s;
        // TIME owns a row of its own: a big, centred range knob is the comb's main control
        const float timeR = 24.f * s;
        rangeKnob(dl, LVC_MINDELAY, LVC_MAXDELAY, "TIME", ImVec2(x0, y), w, false, on, timeR);
        y += 2.f * timeR + 13.f * s + fs(fSmall) * 2.1f + 4.f * s;
        // FEEDBACK and DRY / WET share the smaller row underneath
        const float halfW = (w - 8.f * s) * 0.5f;
        const float smallR = 11.f * s;
        rangeKnob(dl, LVC_MINFEEDBACK, LVC_FEEDBACK, "FEEDBACK", ImVec2(x0, y), halfW, false, on, smallR, true);
        rangeKnob(dl, LVC_MINDLYMIX, LVC_DLYMIX, sendRoute ? "SEND" : "DRY / WET",
                  ImVec2(x0 + halfW + 8.f * s, y), halfW, false, on, smallR, true);
    }

    // ---- antialiased band: filled strip (per-vertex colour) between two contours ----
    void fillBand(ImDrawList* dl, const float* xs, const float* y0, const float* y1, const ImU32* cols, int n)
    {
        if (n < 2)
            return;
        const ImVec2 uv = dl->_Data->TexUvWhitePixel;
        dl->PrimReserve((n - 1) * 6, n * 2);
        const ImDrawIdx base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
        for (int i = 0; i < n; ++i)
        {
            dl->PrimWriteVtx(ImVec2(xs[i], y0[i]), uv, cols[i]);
            dl->PrimWriteVtx(ImVec2(xs[i], y1[i]), uv, cols[i]);
        }
        for (int i = 0; i < n - 1; ++i)
        {
            const ImDrawIdx q = static_cast<ImDrawIdx>(base + i * 2);
            dl->PrimWriteIdx(q); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 1)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 2));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 1)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 3)); dl->PrimWriteIdx(static_cast<ImDrawIdx>(q + 2));
        }
    }

    // antialiased contour, split into runs of the same colour
    void contour(ImDrawList* dl, const float* xs, const float* ys, const ImU32* cols, int n, float thickness)
    {
        int start = 0;
        for (int i = 1; i <= n; ++i)
        {
            if (i == n || cols[i] != cols[start])
            {
                const int end = std::min(n - 1, i); // include the boundary point so runs connect
                const int cnt = end - start + 1;
                if (cnt >= 2)
                {
                    for (int k = 0; k < cnt; ++k)
                        contourPts[k] = ImVec2(xs[start + k], ys[start + k]);
                    dl->AddPolyline(contourPts, cnt, cols[start], 0, thickness);
                }
                start = i;
            }
        }
    }

    // Transient shaper: attack (the hit), pump (the dip right after it), sustain (the tail), with a gain meter
    void drawTransientPanel(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        const float top = panel(dl, a, b, "TRANSIENT");
        const float x0 = a.x + 16.f * s, x1 = b.x - 16.f * s;
        const float w = x1 - x0;
        const bool on = pv[LVC_TRANSIENT] > 0.5f;

        float y = top - 4.f * s;
        fxHeader(dl, x0, x1, y, "SHAPER", LVC_TRANSIENT);
        y += 28.f * s;

        // gain change right now: bipolar meter, boost to the right, cut to the left (+-18 dB)
        {
            const float g = (vis != nullptr && on) ? vis->transientGain.load(std::memory_order_relaxed) : 0.f;
            transMeter = g; // exact gain right now, no decay
            const float mh = 6.f * s, cx = (x0 + x1) * 0.5f;
            dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + mh), U32(P.track), mh * 0.5f);
            const float t = std::max(-1.f, std::min(1.f, transMeter / 18.f));
            if (std::fabs(t) > 0.01f)
            {
                const float xe = cx + t * w * 0.5f;
                gradRect(dl, ImVec2(std::min(cx, xe), y), ImVec2(std::max(cx, xe), y + mh),
                         t > 0.f ? P.b : P.rec, t > 0.f ? P.c : P.a, mh * 0.5f, true);
            }
            dl->AddLine(ImVec2(cx, y - 2.f * s), ImVec2(cx, y + mh + 2.f * s), U32(P.textFaint), 1.f);
            char buf[24];
            std::snprintf(buf, sizeof(buf), "%+.1f dB", transMeter);
            textCentered(dl, fSmall, ImVec2(cx, y + mh + 10.f * s), U32(on ? P.textDim : P.textFaint), buf);
            y += mh + 24.f * s;
        }

        // three knobs, stacked
        const float avail = b.y - 12.f * s - y;
        const float rowH = avail / 3.f;
        const float r = std::max(12.f * s, std::min(18.f * s, (rowH - 34.f * s) * 0.5f));
        static const uint32_t idx[3] = { LVC_TRATTACK, LVC_TRPUMP, LVC_TRSUSTAIN };
        static const char* const lbl[3] = { "ATTACK", "PUMP", "SUSTAIN" };
        for (int k = 0; k < 3; ++k)
        {
            const float cy = y + rowH * k + (rowH - 2.f * r - 32.f * s) * 0.5f + r;
            knob(dl, idx[k], lbl[k], ImVec2((x0 + x1) * 0.5f, cy), r, on, k != 1, w);
            if (ImGui::IsItemHovered())
                tooltip(k == 0 ? "Boost (right) or cut (left) the hit of each transient"
                                 : k == 1 ? "Dip the level right after each hit: the hit stands out without getting louder"
                                          : "Boost (right) or cut (left) the tail after each hit");
        }
    }

    void drawReverbPanel(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        float y = panel(dl, a, b, "REVERB");
        if (panelDice(dl, "reverbdice", a, b))
            randomize(kDiceReverb);
        const float x0 = a.x + 16.f * s, x1 = b.x - 16.f * s;
        const float w = x1 - x0;
        const bool on = pv[LVC_REVERB] > 0.5f;

        y -= 4.f * s;
        fxHeader(dl, x0, x1, y, "PER SLICE", LVC_REVERB);
        y += 20.f * s;

        // send adds a tail after the gate; insert puts the reverb in the slice path and cuts its
        // tail when the next slice plays
        text(dl, fSmall, ImVec2(x0, y + 2.f * s), U32(P.textDim, on ? 1.f : 0.6f), "MODE");
        static const char* const rvModes[2] = { "SEND", "INSERT" };
        segmented(dl, LVC_RVMODE, rvModes, 2, ImVec2(x0, y + 14.f * s), ImVec2(x1, y + 38.f * s), on);
        y += 42.f * s;

        // the two per-slice ranges sit side by side; the tooltip has their exact bounds
        const float cw2 = w * 0.5f, rr = 14.f * s;
        rangeKnob(dl, LVC_RVSENDMIN, LVC_RVSENDMAX, "SEND", ImVec2(x0, y), cw2, false, on, rr, true);
        rangeKnob(dl, LVC_RVDECAYMIN, LVC_RVDECAYMAX, "DECAY", ImVec2(x0 + cw2, y), cw2, false, on, rr, true);
        y += rr * 2.f + 13.f * s + fs(fSmall) * 1.7f + 10.f * s;

        // fill the rest with the chance knob and the tail-shaping pair
        const float gridTop = y, gridBot = b.y - 12.f * s;
        const float rowH = (gridBot - gridTop) * 0.5f;
        const float rc = std::max(18.f * s, std::min(w * 0.28f, rowH * 0.5f - 22.f * s));
        knob(dl, LVC_RVCHANCE, "CHANCE", ImVec2(x0 + w * 0.5f,
             gridTop + (rowH - 2.f * rc - 32.f * s) * 0.5f + rc), rc, on, false, w);
        const float r2 = std::max(14.f * s, std::min(cw2 * 0.5f - 8.f * s, rowH * 0.5f - 22.f * s));
        const float cy2 = gridTop + rowH + (rowH - 2.f * r2 - 32.f * s) * 0.5f + r2;
        knob(dl, LVC_RVSIZE, "SIZE", ImVec2(x0 + cw2 * 0.5f, cy2), r2, on, false, cw2);
        knob(dl, LVC_RVDAMP, "DAMP", ImVec2(x0 + cw2 * 1.5f, cy2), r2, on, false, cw2);
    }

    // ---- Master: a 1U rack unit across the bottom (filters > limiter > VU > output) ----

    // panel LED: lit = theme colour with a soft glow
    void rackLed(ImDrawList* dl, ImVec2 c, float r, bool on, const ImVec4& col)
    {
        if (on)
        {
            dl->AddCircleFilled(c, r * 2.4f, U32(col, 0.14f), 20);
            dl->AddCircleFilled(c, r * 1.6f, U32(col, 0.22f), 20);
        }
        dl->AddCircleFilled(c, r, on ? U32(mix(col, P.text, 0.25f)) : U32(P.track), 16);
        dl->AddCircle(c, r, U32(P.shadow, 0.5f), 16, 1.f);
        if (on)
            dl->AddCircleFilled(ImVec2(c.x - r * 0.3f, c.y - r * 0.3f), r * 0.35f, U32(P.text, 0.6f), 10);
    }

    // a column of LED buttons, one per value of an enum parameter (rack-style selector)
    void rackSelector(ImDrawList* dl, uint32_t idx, const char* const* labels, int count, ImVec2 a, ImVec2 b,
                      bool enabled, const char* const* tips = nullptr)
    {
        const int cur = static_cast<int>(pv[idx] - controlLimits[idx].first + 0.5f);
        const float rowH = (b.y - a.y) / static_cast<float>(std::max(1, count));
        const float al = enabled ? 1.f : 0.5f;
        ImGui::PushID(static_cast<int>(idx) + 7700);
        for (int i = 0; i < count; ++i)
        {
            const ImVec2 ra(a.x, a.y + rowH * i), rb(b.x, a.y + rowH * (i + 1));
            ImGui::PushID(i);
            ImGui::SetCursorScreenPos(ra);
            const bool hit = ImGui::InvisibleButton("##sel", rb - ra);
            const bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            if (hit && enabled && i != cur)
                setParamGesture(idx, controlLimits[idx].first + static_cast<float>(i));
            if (hov)
            {
                dl->AddRectFilled(ra, rb, U32(P.text, 0.06f), 4.f * s);
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (tips != nullptr && tips[i] != nullptr)
                    tooltip("%s", tips[i]);
            }
            const float cy = (ra.y + rb.y) * 0.5f;
            rackLed(dl, ImVec2(ra.x + 8.f * s, cy), 3.2f * s, i == cur && enabled, P.a);
            text(dl, fSmall, ImVec2(ra.x + 18.f * s, cy - fs(fSmall) * 0.5f - 1.f * s),
                 U32(i == cur ? P.text : P.textDim, al), labels[i]);
        }
        ImGui::PopID();
    }

    // a cross-head mounting screw; `turn` rotates the slot so a row of screws doesn't look stamped
    void mountScrew(ImDrawList* dl, ImVec2 c, float r, float turn = 0.f)
    {
        dl->AddCircleFilled(ImVec2(c.x, c.y + 0.8f * s), r, U32(P.shadow, 0.6f), 20); // drop shadow
        dl->AddCircleFilled(c, r, U32(P.knobTop), 20);
        dl->AddCircle(c, r, U32(P.knobRim), 20, 1.f);
        dl->AddCircleFilled(ImVec2(c.x - r * 0.3f, c.y - r * 0.3f), r * 0.35f, U32(P.text, 0.10f), 12); // highlight
        const float a0 = 0.785398f + turn;
        for (int k = 0; k < 2; ++k)
        {
            const float a = a0 + k * 1.570796f;
            const ImVec2 d(std::cos(a) * r * 0.62f, std::sin(a) * r * 0.62f);
            dl->AddLine(ImVec2(c.x - d.x, c.y - d.y), ImVec2(c.x + d.x, c.y + d.y), U32(P.shadow, 0.85f), 1.4f * s);
        }
    }

    // rack ear: the mounting flange with two screws in oval slots
    void rackEar(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        dl->AddRectFilled(a, b, U32(mix(mix(P.panelTop, P.panelBot, 0.5f), P.shadow, 0.3f)), 4.f * s);
        dl->AddRect(a, b, U32(P.panelBorder), 4.f * s, 0, 1.f);
        const float cx = (a.x + b.x) * 0.5f;
        int k = 0;
        for (float cy : { a.y + 16.f * s, b.y - 16.f * s })
        {
            const float r = 5.f * s;
            dl->AddRectFilled(ImVec2(cx - r * 1.5f, cy - r * 1.1f), ImVec2(cx + r * 1.5f, cy + r * 1.1f), U32(P.shadow, 0.45f), r);
            mountScrew(dl, ImVec2(cx, cy), r, 0.3f * k++);
        }
    }

    // ---- LCD drawing helpers (master meter) ----

    // additive blending for light: everything drawn between these two callbacks adds to the screen
    static void lcdAdditiveCallback(const ImDrawList*, const ImDrawCmd*) { glBlendFunc(GL_SRC_ALPHA, GL_ONE); }
    void lcdBeginGlow(ImDrawList* dl) { dl->AddCallback(&HyperCutUI::lcdAdditiveCallback, nullptr); }
    void lcdEndGlow(ImDrawList* dl)   { dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr); }

    // soft bloom around a lit element: stacked, growing rounded rects (draw inside lcdBeginGlow/EndGlow)
    void lcdBloom(ImDrawList* dl, ImVec2 a, ImVec2 b, const ImVec4& col, float amount)
    {
        static const float grow[4]  = { 1.2f, 2.8f, 5.5f, 10.f };
        static const float alpha[4] = { 0.30f, 0.14f, 0.065f, 0.03f };
        for (int i = 0; i < 4; ++i)
        {
            const float g = grow[i] * s;
            dl->AddRectFilled(ImVec2(a.x - g, a.y - g), ImVec2(b.x + g, b.y + g), U32(col, alpha[i] * amount), g + 1.5f * s);
        }
    }

    // One 7-segment cell (slightly italic, like real LCD glass): each segment is a hexagon with pointed
    // ends, the way they are etched. mask bits: a b c d e f g = 1..64.
    void lcdDigit(ImDrawList* dl, ImVec2 o, float h, uint8_t mask, const ImVec4& col, float alpha, bool dp = false)
    {
        const float w = h * 0.58f, t = std::max(1.6f, h * 0.15f), ht = t * 0.5f, gap = std::max(0.6f, t * 0.18f);
        auto P2 = [&](float x, float y) { return ImVec2(o.x + x + (h - y) * 0.08f, o.y + y); };
        const ImU32 c = U32(col, alpha);
        auto hseg = [&](float y) {
            const ImVec2 pts[6] = { P2(ht + gap, y), P2(t + gap, y - ht), P2(w - t - gap, y - ht),
                                    P2(w - ht - gap, y), P2(w - t - gap, y + ht), P2(t + gap, y + ht) };
            dl->AddConvexPolyFilled(pts, 6, c);
        };
        auto vseg = [&](float x, float ya, float yb) {
            const ImVec2 pts[6] = { P2(x, ya + gap), P2(x + ht, ya + ht + gap), P2(x + ht, yb - ht - gap),
                                    P2(x, yb - gap), P2(x - ht, yb - ht - gap), P2(x - ht, ya + ht + gap) };
            dl->AddConvexPolyFilled(pts, 6, c);
        };
        const float top = ht, mid = h * 0.5f, bot = h - ht, left = ht, right = w - ht;
        if (mask & 0x01) hseg(top);
        if (mask & 0x02) vseg(right, top, mid);
        if (mask & 0x04) vseg(right, mid, bot);
        if (mask & 0x08) hseg(bot);
        if (mask & 0x10) vseg(left, mid, bot);
        if (mask & 0x20) vseg(left, top, mid);
        if (mask & 0x40) hseg(mid);
        if (dp)
            dl->AddCircleFilled(P2(w + t * 0.85f, bot), t * 0.55f, c, 10);
    }

    static uint8_t lcdMask(char ch)
    {
        static const uint8_t digits[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
        if (ch >= '0' && ch <= '9') return digits[ch - '0'];
        if (ch == '-') return 0x40;
        return 0;
    }

    // A right-aligned 7-segment number: `cells` digit cells, unlit cells show the ghost "8".
    // pass 0 = base (ghosts + lit), pass 1 = glow (lit only, wide and faint)
    void lcdNumber(ImDrawList* dl, ImVec2 rightTop, float h, int cells, const char* str, const ImVec4& col, int pass)
    {
        // split the string into cells, attaching '.' to the digit before it
        char ch[8] = {};
        bool dp[8] = {};
        int n = 0;
        for (const char* p = str; *p && n < 8; ++p)
        {
            if (*p == '.') { if (n > 0) dp[n - 1] = true; continue; }
            ch[n++] = *p;
        }
        const float cw = h * 0.58f + h * 0.40f; // room for the decimal point between cells
        for (int i = 0; i < cells; ++i)
        {
            const int si = n - cells + i; // right aligned
            const ImVec2 o(rightTop.x - cw * (cells - i), rightTop.y);
            const uint8_t m = si >= 0 ? lcdMask(ch[si]) : 0;
            const bool d = si >= 0 && dp[si];
            if (pass == 0)
            {
                lcdDigit(dl, o, h, 0x7F, col, 0.05f, true); // ghost segments of the LCD glass
                lcdDigit(dl, o, h, m, mix(col, hex(0xFFFFFF), 0.2f), 1.f, d);
            }
            else if (m != 0)
            {
                // soft halo behind each lit digit (inside lcdBeginGlow / lcdEndGlow)
                lcdBloom(dl, ImVec2(o.x + h * 0.15f, o.y + h * 0.2f), ImVec2(o.x + h * 0.5f, o.y + h * 0.8f), col, 0.2f);
                lcdDigit(dl, o, h, m, col, 0.35f, d); // brightens the segments themselves
            }
        }
    }

    // Master peak meter on a backlit LCD: per channel a solid bar for the average (RMS, ~300 ms) with the
    // instantaneous peak as a separate brighter segment and a peak hold above it, plus a gain-reduction
    // ladder lit from the right and 7-segment readouts. The scale is stretched toward the top
    // (2 dB per segment below -24, 1 dB to -12, 0.5 dB above). OVER latches; click the screen to clear it.
    static constexpr int kMeterSegs = 48;

    static float meterIndexOfDb(float db) // 0 .. kMeterSegs
    {
        if (db <= -48.f) return 0.f;
        if (db <= -24.f) return (db + 48.f) * 0.5f;
        if (db <= -12.f) return 12.f + (db + 24.f);
        return std::min(static_cast<float>(kMeterSegs), 24.f + (db + 12.f) * 2.f);
    }

    void rackMeter(ImDrawList* dl, ImVec2 a, ImVec2 b, bool limOn)
    {
        const float dt = std::max(0.001f, std::min(0.1f, ImGui::GetIO().DeltaTime));
        const double now = ImGui::GetTime();

        // ---- ballistics ----
        float avgDb[2] = { -100.f, -100.f };
        if (vis != nullptr)
        {
            const float pk[2] = { vis->outPeakL.exchange(0.f, std::memory_order_relaxed),
                                  vis->outPeakR.exchange(0.f, std::memory_order_relaxed) };
            const float rms[2] = { vis->outRmsL.load(std::memory_order_relaxed), vis->outRmsR.load(std::memory_order_relaxed) };
            for (int c = 0; c < 2; ++c)
            {
                const float pdb = pk[c] > 1e-6f ? 20.f * std::log10(pk[c]) : -100.f;
                meterPeakDb[c] = std::max(pdb, meterPeakDb[c] - 26.f * dt); // ~26 dB/s fall
                if (meterPeakDb[c] >= meterHoldDb[c] || now - meterHoldT[c] > 1.6)
                {
                    meterHoldDb[c] = meterPeakDb[c];
                    meterHoldT[c] = now;
                }
                if (pk[c] >= 0.9988f) // -0.01 dBFS
                    meterOver[c] = true;
                avgDb[c] = rms[c] > 1e-6f ? 20.f * std::log10(rms[c]) : -100.f;
            }
        }
        const float gr = (vis != nullptr && limOn) ? vis->limiterGR.load(std::memory_order_relaxed) : 0.f;

        // ---- palette: the theme's meter zones (low is also the screen ink), see kMeterColors ----
        const uint32_t* mc = kMeterColors[std::max(0, std::min(kNumThemes - 1, themeIndex))];
        const ImVec4 cCyan = hex(mc[0]), cAmber = hex(mc[1]), cRed = hex(mc[2]);
        auto zoneCol = [&](float db) { return db > -3.f ? cRed : (db > -12.f ? cAmber : cCyan); };
        auto segLower = [](int i) { // dB at the low edge of segment i
            if (i < 12) return -48.f + 2.f * i;
            if (i < 24) return -24.f + (i - 12);
            return -12.f + 0.5f * (i - 24);
        };
        auto segOf = [](float db) { return db <= -48.f ? -1 : static_cast<int>(std::ceil(meterIndexOfDb(db))) - 1; };

        // ---- bezel and screen ----
        gradRect(dl, a, b, hex(0x1A1D22), hex(0x0B0C0F), 7.f * s);
        dl->AddRect(a, b, U32(hex(0x000000), 0.8f), 7.f * s, 0, 1.5f * s);
        dl->AddLine(ImVec2(a.x + 7.f * s, b.y - 1.f), ImVec2(b.x - 7.f * s, b.y - 1.f), U32(hex(0xFFFFFF), 0.07f), 1.f);
        const float bz = 4.f * s;
        const ImVec2 sa(a.x + bz, a.y + bz), sb(b.x - bz, b.y - bz);
        // backlight: near-black glass with a faint cast of the theme's low colour
        dl->AddRectFilled(sa, sb, U32(mix(cCyan, hex(0x000000), 0.94f)), 4.f * s);

        ImGui::SetCursorScreenPos(a);
        if (ImGui::InvisibleButton("##meterclear", b - a))
            meterOver[0] = meterOver[1] = false;
        if (ImGui::IsItemHovered())
            tooltip("Output peak meter: bar = average (RMS), bright segment = peak, with peak hold.\n"
                    "GR = limiter gain reduction. Click to clear the OVER lights.");

        dl->PushClipRect(sa, sb, true);
        const ImVec4 inkDim = mix(cCyan, hex(0x000000), 0.45f);
        const float px = 7.f * s;

        // layout: bars on the left, 7-segment readouts on the right
        const float readW = std::min(160.f * s, (sb.x - sa.x) * 0.32f);
        const float labW = 14.f * s;
        const float bx0 = sa.x + px + labW, bx1 = sb.x - readW - 10.f * s;
        const float bw = bx1 - bx0;
        const float scaleH = fs(fSmall);
        const float rowH = std::max(6.f * s, (sb.y - sa.y - px * 2.f - scaleH * 2.f - 9.f * s) / 3.f);
        const float segGap = std::max(1.f, 1.3f * s);
        const float segW = (bw - segGap * (kMeterSegs - 1)) / kMeterSegs;

        struct Lit { ImVec2 a, b; ImVec4 col; float amt; };
        Lit lit[kMeterSegs * 2 + 24];
        int nLit = 0;

        float y = sa.y + px - 2.f * s;
        // level scale
        {
            static const int marks[] = { -40, -30, -24, -18, -12, -9, -6, -3, 0 };
            for (int m : marks)
            {
                const float x = bx0 + bw * meterIndexOfDb(static_cast<float>(m)) / kMeterSegs;
                char t[8];
                std::snprintf(t, sizeof(t), "%d", m);
                const ImVec2 ts = textSize(fSmall, t);
                text(dl, fSmall, ImVec2(std::min(bx1 - ts.x, std::max(bx0, x - ts.x * 0.5f)), y), U32(inkDim), t);
            }
            y += scaleH + 2.f * s;
        }

        static const char* const chName[2] = { "L", "R" };
        for (int c = 0; c < 2; ++c)
        {
            const float ry0 = y, ry1 = y + rowH;
            textCentered(dl, fSmall, ImVec2(sa.x + px + labW * 0.4f, (ry0 + ry1) * 0.5f), U32(cCyan, 0.8f), chName[c]);
            const int pkSeg = segOf(meterPeakDb[c]);
            const int holdSeg = meterHoldDb[c] > -60.f ? segOf(meterHoldDb[c]) : -1;
            for (int i = 0; i < kMeterSegs; ++i)
            {
                const float lo = segLower(i);
                const float x0 = bx0 + i * (segW + segGap);
                const ImVec4 col = zoneCol(lo + 0.01f);
                const bool avgOn = avgDb[c] > lo;
                const bool pkOn = i == pkSeg, holdOn = i == holdSeg;
                const ImVec2 qa(x0, ry0), qb(x0 + segW, ry1);
                if (! avgOn && ! pkOn && ! holdOn)
                {
                    dl->AddRectFilled(qa, qb, U32(col, 0.07f), 1.f * s); // ghost segment
                    continue;
                }
                const float amt = pkOn ? 1.f : (holdOn ? 0.8f : 0.6f);
                dl->AddRectFilled(qa, qb, U32(mix(col, hex(0xFFFFFF), pkOn ? 0.35f : 0.1f), pkOn ? 1.f : 0.9f), 1.f * s);
                if (nLit < static_cast<int>(sizeof(lit) / sizeof(lit[0])))
                    lit[nLit++] = { qa, qb, col, amt };
            }
            y = ry1 + 2.f * s;
        }

        // gain reduction: 20 x 1 dB, lit from the right (0 dB) toward the left
        y += 3.f * s;
        {
            const float ry0 = y, ry1 = y + rowH;
            textCentered(dl, fSmall, ImVec2(sa.x + px + labW * 0.4f, (ry0 + ry1) * 0.5f), U32(cAmber, 0.8f), "GR");
            const int n = 20;
            const float w2 = (bw - segGap * (n - 1)) / n;
            for (int k = 0; k < n; ++k)
            {
                const float x1 = bx1 - k * (w2 + segGap);
                const bool on = gr > static_cast<float>(k) + 0.25f;
                const ImVec4 col = k < 6 ? cAmber : (k < 12 ? mix(cAmber, cRed, 0.5f) : cRed);
                const ImVec2 qa(x1 - w2, ry0), qb(x1, ry1);
                dl->AddRectFilled(qa, qb, U32(on ? mix(col, hex(0xFFFFFF), 0.1f) : col, on ? 0.92f : 0.07f), 1.f * s);
                if (on && nLit < static_cast<int>(sizeof(lit) / sizeof(lit[0])))
                    lit[nLit++] = { qa, qb, col, 0.7f };
            }
            y = ry1 + 2.f * s;
            static const int grMarks[] = { 0, 3, 6, 10, 15, 20 };
            for (int m : grMarks)
            {
                const float x = bx1 - (bw * static_cast<float>(m) / n);
                char t[8];
                std::snprintf(t, sizeof(t), "%d", m);
                const ImVec2 ts = textSize(fSmall, t);
                text(dl, fSmall, ImVec2(std::min(bx1 - ts.x, std::max(bx0, x - ts.x * 0.5f)), y), U32(inkDim), t);
            }
        }

        // 7-segment readouts: peak hold L / R and gain reduction
        const float rx0 = sb.x - readW, rx1 = sb.x - px;
        dl->AddLine(ImVec2(rx0 - 5.f * s, sa.y + 6.f * s), ImVec2(rx0 - 5.f * s, sb.y - 6.f * s), U32(cCyan, 0.12f), 1.f);
        const float lineH = (sb.y - sa.y - 8.f * s) / 3.f;
        const float digH = std::min(lineH * 0.8f, 18.f * s);
        struct Readout { const char* label; char value[12]; ImVec4 col; bool over; };
        Readout ro[3];
        for (int c = 0; c < 2; ++c)
        {
            ro[c].label = chName[c];
            if (meterHoldDb[c] > -60.f)
                std::snprintf(ro[c].value, sizeof(ro[c].value), "%.1f", std::max(-59.9f, std::min(9.9f, meterHoldDb[c])));
            else
                std::snprintf(ro[c].value, sizeof(ro[c].value), "---");
            ro[c].col = meterHoldDb[c] > -60.f ? zoneCol(meterHoldDb[c]) : cCyan;
            ro[c].over = meterOver[c];
        }
        ro[2].label = "GR";
        std::snprintf(ro[2].value, sizeof(ro[2].value), gr > 0.05f ? "-%.1f" : "0.0", std::min(gr, 59.9f));
        ro[2].col = cAmber;
        ro[2].over = false;
        auto rowTop = [&](int i) { return sa.y + 4.f * s + lineH * i + (lineH - digH) * 0.5f; };
        for (int i = 0; i < 3; ++i)
        {
            const float ty = rowTop(i);
            text(dl, fSmall, ImVec2(rx0, ty + digH * 0.5f - fs(fSmall) * 0.5f), U32(ro[i].col, 0.75f), ro[i].label);
            if (i < 2)
                text(dl, fSmall, ImVec2(rx0 + 14.f * s, ty + digH * 0.5f - fs(fSmall) * 0.5f),
                     U32(cRed, ro[i].over ? 1.f : 0.10f), "OVER");
            lcdNumber(dl, ImVec2(rx1, ty), digH, 4, ro[i].value, ro[i].col, 0);
        }

        // dot-matrix pixel grid over the bar area (the 7-segment glass stays smooth so digits read cleanly)
        {
            const float pitch = std::max(2.f, 2.2f * s);
            const ImU32 gc = U32(hex(0x000000), 0.22f);
            const float gx1 = rx0 - 6.f * s;
            for (float gx = sa.x; gx < gx1; gx += pitch)
                dl->AddLine(ImVec2(gx, sa.y), ImVec2(gx, sb.y), gc, 1.f);
            for (float gy = sa.y; gy < sb.y; gy += pitch)
                dl->AddLine(ImVec2(sa.x, gy), ImVec2(gx1, gy), gc, 1.f);
        }
        dl->PopClipRect();

        // ---- light: bloom on every lit element, plus the backlight spilling onto the bezel ----
        lcdBeginGlow(dl);
        dl->PushClipRect(ImVec2(a.x - 14.f * s, a.y - 10.f * s), ImVec2(b.x + 14.f * s, b.y + 10.f * s), true);
        for (int i = 0; i < nLit; ++i)
            lcdBloom(dl, lit[i].a, lit[i].b, lit[i].col, lit[i].amt);
        for (int i = 0; i < 3; ++i)
        {
            lcdNumber(dl, ImVec2(rx1, rowTop(i)), digH, 4, ro[i].value, ro[i].col, 1);
            if (i < 2 && ro[i].over)
            {
                const ImVec2 ts = textSize(fSmall, "OVER");
                const ImVec2 oa(rx0 + 14.f * s, rowTop(i) + digH * 0.5f - fs(fSmall) * 0.5f);
                lcdBloom(dl, oa, oa + ts, cRed, 0.9f);
            }
        }
        dl->PopClipRect();
        lcdEndGlow(dl);

        // glass: a diagonal reflection and a crisp top edge
        dl->AddRectFilledMultiColor(sa, ImVec2(sb.x, sa.y + (sb.y - sa.y) * 0.42f),
                                    U32(hex(0xFFFFFF), 0.07f), U32(hex(0xFFFFFF), 0.02f),
                                    U32(hex(0xFFFFFF), 0.f), U32(hex(0xFFFFFF), 0.f));
        dl->AddLine(ImVec2(sa.x + 4.f * s, sa.y + 1.f), ImVec2(sb.x - 4.f * s, sa.y + 1.f), U32(hex(0xFFFFFF), 0.10f), 1.f);
    }

    // shared 1U chassis: shadow, flat face, top highlight and both rack ears; returns the ear width
    float rackChassis(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        for (int i = 1; i <= 4; ++i)
        {
            const float g = i * 2.5f * s;
            dl->AddRectFilled(ImVec2(a.x - g * 0.5f, a.y + g * 0.6f), ImVec2(b.x + g * 0.5f, b.y + g), U32(P.shadow, 0.10f), 6.f * s + g);
        }
        dl->AddRectFilled(a, b, U32(mix(P.panelTop, P.panelBot, 0.5f)), 6.f * s);
        dl->AddRect(a, b, U32(P.panelBorder), 6.f * s, 0, 1.f);
        dl->AddLine(ImVec2(a.x + 6.f * s, a.y + 1.f), ImVec2(b.x - 6.f * s, a.y + 1.f),
                    U32(P.dark ? hex(0xFFFFFF, 0.07f) : hex(0xFFFFFF, 0.9f)), 1.f);
        const float earW = 30.f * s;
        rackEar(dl, a, ImVec2(a.x + earW, b.y));
        rackEar(dl, ImVec2(b.x - earW, a.y), b);
        return earW;
    }

    void rackDivider(ImDrawList* dl, float x, float top, float bot)
    {
        dl->AddLine(ImVec2(x, top), ImVec2(x, bot), U32(P.shadow, 0.35f), 1.f);
        dl->AddLine(ImVec2(x + 1.f, top), ImVec2(x + 1.f, bot), U32(P.dark ? hex(0xFFFFFF, 0.05f) : hex(0xFFFFFF, 0.7f)), 1.f);
    }

    // Presets of the dynamics module, per mode: the parameters each one sets, their names and values.
    struct DynPresetSet { const uint32_t* ids; int nParams; int count; const char* (*name)(int); const float* (*values)(int); };
    static DynPresetSet dynPresetSet(int mode)
    {
        static const uint32_t limIds[3] = { LVC_LIMMODE, LVC_LIMCEIL, LVC_LIMREL };
        static const uint32_t cmpIds[4] = { LVC_CMPTHR, LVC_CMPRATIO, LVC_CMPATT, LVC_CMPREL };
        static const uint32_t mbIds[9]  = { LVC_MBDEPTH, LVC_MBTIME, LVC_MBUP, LVC_MBDOWN, LVC_MBLOW, LVC_MBMID, LVC_MBHIGH, LVC_MBIN, LVC_MBOUT };
        if (mode == 1)
            return { cmpIds, 4, LVC_CMP_PRESET_COUNT, [](int p) { return LVC_CMP_PRESETS[p].name; },
                     [](int p) -> const float* { return LVC_CMP_PRESETS[p].v; } };
        if (mode == 2)
            return { mbIds, 9, LVC_MB_PRESET_COUNT, [](int p) { return LVC_MB_PRESETS[p].name; },
                     [](int p) -> const float* { return LVC_MB_PRESETS[p].v; } };
        return { limIds, 3, LVC_LIM_PRESET_COUNT, [](int p) { return LVC_LIM_PRESETS[p].name; },
                 [](int p) -> const float* { return LVC_LIM_PRESETS[p].v; } };
    }

    // which preset of the mode the current settings match (-1 = custom)
    int dynPresetIndex(int mode) const
    {
        const DynPresetSet ps = dynPresetSet(mode);
        for (int p = 0; p < ps.count; ++p)
        {
            const float* v = ps.values(p);
            bool same = true;
            for (int k = 0; k < ps.nParams && same; ++k)
                same = std::fabs(pv[ps.ids[k]] - v[k]) < 0.005f * std::max(1.f, std::fabs(v[k]));
            if (same)
                return p;
        }
        return -1;
    }

    // applying a preset also switches the module on, in that mode
    void dynApplyPreset(int mode, int p)
    {
        const DynPresetSet ps = dynPresetSet(mode);
        const float* v = ps.values(p);
        for (int k = 0; k < ps.nParams; ++k)
            setParamGesture(ps.ids[k], v[k]);
        if (static_cast<int>(pv[LVC_DYNMODE] + 0.5f) != mode)
            setParamGesture(LVC_DYNMODE, static_cast<float>(mode));
        if (pv[LVC_LIMITER] <= 0.5f)
            setParamGesture(LVC_LIMITER, 1.f);
    }

    // OTT-style band display on the LCD: per band (high on top, like OTT) the level across -60..0 dBFS,
    // with the upward zone (below its threshold) and the downward zone (above its threshold) marked,
    // and a 7-segment readout of the gain the band is getting (arrow up = lifted, down = squashed).
    void mbDisplay(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on)
    {
        const uint32_t* mc = kMeterColors[std::max(0, std::min(kNumThemes - 1, themeIndex))];
        const ImVec4 cLow = hex(mc[0]), cMid = hex(mc[1]), cHigh = hex(mc[2]);
        const ImVec4 ink = mix(cLow, hex(0x000000), 0.45f);

        gradRect(dl, a, b, hex(0x1A1D22), hex(0x0B0C0F), 7.f * s);
        dl->AddRect(a, b, U32(hex(0x000000), 0.8f), 7.f * s, 0, 1.5f * s);
        const float bz = 4.f * s;
        const ImVec2 sa(a.x + bz, a.y + bz), sb(b.x - bz, b.y - bz);
        dl->AddRectFilled(sa, sb, U32(mix(cLow, hex(0x000000), 0.94f)), 4.f * s);
        dl->PushClipRect(sa, sb, true);

        const float dt = std::max(0.001f, std::min(0.1f, ImGui::GetIO().DeltaTime));
        static const int order[3] = { 2, 1, 0 };          // high, mid, low (top to bottom)
        static const char* const names[3] = { "L", "M", "H" };
        const float px = 7.f * s, labW = 14.f * s, readW = 70.f * s;
        const float bx0 = sa.x + px + labW, bx1 = sb.x - readW - 8.f * s, bw = bx1 - bx0;
        const float rowGap = 3.f * s;
        const float rowH = (sb.y - sa.y - px * 2.f - rowGap * 2.f) / 3.f;
        const int segs = 30; // 2 dB each, -60 .. 0 dBFS
        const float segGap = std::max(1.f, 1.3f * s), segW = (bw - segGap * (segs - 1)) / segs;
        auto xOfDb = [&](float db) { return bx0 + bw * std::max(0.f, std::min(1.f, (db + 60.f) / 60.f)); };

        struct Lit { ImVec2 a, b; ImVec4 col; };
        Lit lit[3 * 30];
        int nLit = 0;
        float gains[3];
        for (int r = 0; r < 3; ++r)
        {
            const int bnd = order[r];
            const float lvl = (on && vis != nullptr) ? vis->mbLevel[bnd].load(std::memory_order_relaxed) : -120.f;
            const float g = (on && vis != nullptr) ? vis->mbGain[bnd].load(std::memory_order_relaxed) : 0.f;
            mbLevelDisp[bnd] = std::max(lvl, mbLevelDisp[bnd] - 40.f * dt);
            mbGainDisp[bnd] += (g - mbGainDisp[bnd]) * std::min(1.f, dt * 12.f);
            gains[r] = mbGainDisp[bnd];

            const float y0 = sa.y + px + r * (rowH + rowGap), y1 = y0 + rowH;
            textCentered(dl, fSmall, ImVec2(sa.x + px + labW * 0.4f, (y0 + y1) * 0.5f), U32(cLow, 0.8f), names[bnd]);
            const float tu = Multiband::upThresholdDb(bnd), td = Multiband::downThresholdDb(bnd);
            // zone shading: upward (left of the up threshold) and downward (right of the down threshold)
            dl->AddRectFilled(ImVec2(bx0, y0), ImVec2(xOfDb(tu), y1), U32(cLow, 0.06f), 1.f * s);
            dl->AddRectFilled(ImVec2(xOfDb(td), y0), ImVec2(bx1, y1), U32(cHigh, 0.06f), 1.f * s);
            for (int i = 0; i < segs; ++i)
            {
                const float lo = -60.f + 2.f * i;
                const float x0 = bx0 + i * (segW + segGap);
                const ImVec4 col = lo + 1.f < tu ? cLow : (lo + 1.f > td ? cHigh : cMid);
                const bool onSeg = mbLevelDisp[bnd] > lo;
                const ImVec2 qa(x0, y0 + rowH * 0.18f), qb(x0 + segW, y1 - rowH * 0.18f);
                dl->AddRectFilled(qa, qb, U32(onSeg ? mix(col, hex(0xFFFFFF), 0.1f) : col, onSeg ? 0.9f : 0.08f), 1.f * s);
                if (onSeg && nLit < 90)
                    lit[nLit++] = { qa, qb, col };
            }
            // threshold ticks
            dl->AddLine(ImVec2(xOfDb(tu), y0 - 1.f * s), ImVec2(xOfDb(tu), y1 + 1.f * s), U32(cLow, 0.9f), 1.5f * s);
            dl->AddLine(ImVec2(xOfDb(td), y0 - 1.f * s), ImVec2(xOfDb(td), y1 + 1.f * s), U32(cHigh, 0.9f), 1.5f * s);

            // gain readout with a direction arrow
            const float gdb = gains[r];
            char buf[12];
            std::snprintf(buf, sizeof(buf), "%.1f", std::min(59.9f, std::fabs(gdb)));
            const ImVec4 gcol = gdb > 0.05f ? cLow : (gdb < -0.05f ? cHigh : cMid);
            const float digH = std::min(rowH * 0.9f, 16.f * s);
            const float ty = (y0 + y1) * 0.5f - digH * 0.5f;
            lcdNumber(dl, ImVec2(sb.x - px, ty), digH, 3, buf, gcol, 0);
            const float ax = sb.x - readW - 2.f * s, ay = (y0 + y1) * 0.5f, ah = digH * 0.32f;
            if (gdb > 0.05f)
                dl->AddTriangleFilled(ImVec2(ax, ay + ah), ImVec2(ax + ah * 2.f, ay + ah), ImVec2(ax + ah, ay - ah), U32(gcol));
            else if (gdb < -0.05f)
                dl->AddTriangleFilled(ImVec2(ax, ay - ah), ImVec2(ax + ah * 2.f, ay - ah), ImVec2(ax + ah, ay + ah), U32(gcol));
        }
        // pixel grid over the bars
        {
            const float pitch = std::max(2.f, 2.2f * s);
            const ImU32 gc = U32(hex(0x000000), 0.22f);
            for (float gx = sa.x; gx < bx1 + 2.f * s; gx += pitch)
                dl->AddLine(ImVec2(gx, sa.y), ImVec2(gx, sb.y), gc, 1.f);
            for (float gy = sa.y; gy < sb.y; gy += pitch)
                dl->AddLine(ImVec2(sa.x, gy), ImVec2(bx1 + 2.f * s, gy), gc, 1.f);
        }
        if (! on)
            textCentered(dl, fBold, ImVec2((bx0 + bx1) * 0.5f, (sa.y + sb.y) * 0.5f), U32(ink), "BYPASS");
        dl->PopClipRect();

        // bloom on lit segments and digits
        lcdBeginGlow(dl);
        for (int i = 0; i < nLit; ++i)
            lcdBloom(dl, lit[i].a, lit[i].b, lit[i].col, 0.55f);
        for (int r = 0; r < 3; ++r)
        {
            const float y0 = sa.y + px + r * (rowH + rowGap), y1 = y0 + rowH;
            const float digH = std::min(rowH * 0.9f, 16.f * s);
            char buf[12];
            std::snprintf(buf, sizeof(buf), "%.1f", std::min(59.9f, std::fabs(gains[r])));
            const ImVec4 gcol = gains[r] > 0.05f ? cLow : (gains[r] < -0.05f ? cHigh : cMid);
            lcdNumber(dl, ImVec2(sb.x - px, (y0 + y1) * 0.5f - digH * 0.5f), digH, 3, buf, gcol, 1);
        }
        lcdEndGlow(dl);

        dl->AddRectFilledMultiColor(sa, ImVec2(sb.x, sa.y + (sb.y - sa.y) * 0.42f),
                                    U32(hex(0xFFFFFF), 0.07f), U32(hex(0xFFFFFF), 0.02f),
                                    U32(hex(0xFFFFFF), 0.f), U32(hex(0xFFFFFF), 0.f));
    }

    void drawMasterRack(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        // chassis
        for (int i = 1; i <= 4; ++i)
        {
            const float g = i * 2.5f * s;
            dl->AddRectFilled(ImVec2(a.x - g * 0.5f, a.y + g * 0.6f), ImVec2(b.x + g * 0.5f, b.y + g), U32(P.shadow, 0.10f), 6.f * s + g);
        }
        dl->AddRectFilled(a, b, U32(mix(P.panelTop, P.panelBot, 0.5f)), 6.f * s);
        dl->AddRect(a, b, U32(P.panelBorder), 6.f * s, 0, 1.f);
        dl->AddLine(ImVec2(a.x + 6.f * s, a.y + 1.f), ImVec2(b.x - 6.f * s, a.y + 1.f),
                    U32(P.dark ? hex(0xFFFFFF, 0.07f) : hex(0xFFFFFF, 0.9f)), 1.f);

        const float earW = 30.f * s;
        rackEar(dl, a, ImVec2(a.x + earW, b.y));
        rackEar(dl, ImVec2(b.x - earW, a.y), b);

        const bool limOn = pv[LVC_LIMITER] > 0.5f;
        const int limMode = limit<int>(static_cast<int>(pv[LVC_LIMMODE] + 0.5f), 0, LVC_LIMMODE_COUNT - 1);
        const int dynMode = limit<int>(static_cast<int>(pv[LVC_DYNMODE] + 0.5f), 0, LVC_DYNMODE_COUNT - 1);

        // sections, left to right in signal order; the dynamics module widens for the multiband controls
        enum { kBrand, kFilter, kLimiter, kMeter, kOutput, kSections };
        const float weight[kSections] = { 1.0f, 1.3f, dynMode == 2 ? 4.7f : 2.9f, 3.0f, 2.2f };
        float total = 0.f;
        for (float wgt : weight) total += wgt;
        const float x0 = a.x + earW + 6.f * s, x1 = b.x - earW - 6.f * s;
        float sx[kSections + 1];
        sx[0] = x0;
        for (int k = 0; k < kSections; ++k)
            sx[k + 1] = sx[k] + (x1 - x0) * weight[k] / total;

        const float top = a.y + 10.f * s, bot = b.y - 8.f * s;
        const float labelY = top;
        auto sectionLabel = [&](int k, const char* t) {
            text(dl, fSmall, ImVec2(sx[k] + 12.f * s, labelY), U32(P.textFaint), t);
        };
        for (int k = 1; k < kSections; ++k)
        {
            // engraved divider
            dl->AddLine(ImVec2(sx[k], top), ImVec2(sx[k], bot), U32(P.shadow, 0.35f), 1.f);
            dl->AddLine(ImVec2(sx[k] + 1.f, top), ImVec2(sx[k] + 1.f, bot), U32(P.dark ? hex(0xFFFFFF, 0.05f) : hex(0xFFFFFF, 0.7f)), 1.f);
        }

        const float r = 16.f * s;
        const float knobCy = top + fs(fSmall) + 8.f * s + r;

        // ---- brand plate ----
        {
            const float bx = sx[kBrand] + 6.f * s;
            text(dl, fBold, ImVec2(bx, top + 4.f * s), U32(P.text), "MASTER");
            text(dl, fSmall, ImVec2(bx, top + 4.f * s + fs(fBold) + 2.f * s), U32(P.textFaint), "OUTPUT STAGE");
            if (dice(dl, "masterdice", ImVec2(sx[kBrand + 1] - 20.f * s, top + 12.f * s), 20.f * s))
                randomize(kDiceMaster);
            // dynamics mode, right under the title: limiter / compressor / multiband
            static const char* const modeNames[LVC_DYNMODE_COUNT] = { "LIMIT", "COMP", "MULTI" };
            const float my = top + 4.f * s + fs(fBold) + fs(fSmall) + 10.f * s;
            const ImVec2 qa(bx - 2.f * s, my), qb(sx[kBrand + 1] - 8.f * s, my + 20.f * s);
            segmented(dl, LVC_DYNMODE, modeNames, LVC_DYNMODE_COUNT, qa, qb, true);
            if (ImGui::IsMouseHoveringRect(qa, qb))
                tooltip("Dynamics mode\nLIMIT: brickwall ceiling with a choice of characters\n"
                        "COMP: single-band compressor\nMULTI: OTT-style three-band upward / downward compression");

            // presets of the selected mode, right under the mode switch
            const int cur = dynPresetIndex(dynMode);
            const DynPresetSet ps = dynPresetSet(dynMode);
            const ImVec2 da(qa.x, qb.y + 4.f * s), db(qb.x, bot + 2.f * s);
            if (dropdown(dl, "##dynpresetdrop", "", cur >= 0 ? ps.name(cur) : "Custom", da, db, true,
                         "Presets for the selected dynamics mode"))
                ImGui::OpenPopup("##dynpresetpopup");
            static const char* names[16];
            const int n = std::min(16, ps.count);
            for (int p = 0; p < n; ++p)
                names[p] = ps.name(p);
            static const char* const titles[LVC_DYNMODE_COUNT] = { "LIMITER PRESET", "COMPRESSOR PRESET", "MULTIBAND PRESET" };
            int sel = 0;
            ImGui::SetNextWindowPos(ImVec2(da.x, da.y - 4.f * s), ImGuiCond_Always, ImVec2(0.f, 1.f)); // opens upward
            if (dropdownPopup("##dynpresetpopup", titles[dynMode], names, n, cur, sel))
                dynApplyPreset(dynMode, sel);
        }

        // ---- filters ----
        {
            sectionLabel(kFilter, "FILTERS");
            const float cw = (sx[kFilter + 1] - sx[kFilter]) * 0.5f;
            knob(dl, LVC_MASTERHPFREQ, "HIGHPASS", ImVec2(sx[kFilter] + cw * 0.5f, knobCy), r, true, false, cw);
            knob(dl, LVC_MASTERLPFREQ, "LOWPASS", ImVec2(sx[kFilter] + cw * 1.5f, knobCy), r, true, false, cw);
        }

        // ---- dynamics module: on / off, mode (limiter / compressor / multiband) and that mode's controls ----
        {
            const float lx0 = sx[kLimiter], lx1 = sx[kLimiter + 1];
            static const char* const dynNames[LVC_DYNMODE_COUNT] = { "LIMITER", "COMPRESSOR", "MULTIBAND" };
            sectionLabel(kLimiter, dynNames[dynMode]);
            toggle(dl, LVC_LIMITER, ImVec2(lx0 + 12.f * s, top + fs(fSmall) + 8.f * s));
            const float mx0 = std::max(lx0 + 62.f * s, lx0 + 22.f * s + textSize(fSmall, dynNames[dynMode]).x);

            if (dynMode == 0)
            {
                static const char* const charNames[LVC_LIMMODE_COUNT] = { "LIMIT", "SOFT CLIP", "HARD CLIP", "TRANSIENT", "SATURATE" };
                static const char* const tips[LVC_LIMMODE_COUNT] = {
                    "Limiter: lookahead gain reduction, clean and transparent",
                    "Soft Clip: a smooth shoulder into the ceiling, warm and loud",
                    "Hard Clip: flat-tops everything above the ceiling, the most aggressive",
                    "Transient Clip: clips the body for density, but turns the transients down\n"
                    "cleanly with the lookahead instead of clipping them, so the punch survives",
                    "Saturate: tanh saturation that rounds the whole signal into the ceiling" };
                const float selW = 104.f * s;
                rackSelector(dl, LVC_LIMMODE, charNames, LVC_LIMMODE_COUNT, ImVec2(mx0, top - 2.f * s), ImVec2(mx0 + selW, bot), limOn, tips);
                // release only exists where the gain is ridden (limiter and transient clip)
                const bool relOn = limOn && (limMode == 0 || limMode == 3);
                const float kx0 = mx0 + selW + 4.f * s;
                const float cw = (lx1 - kx0) * 0.5f;
                knob(dl, LVC_LIMCEIL, "CEILING", ImVec2(kx0 + cw * 0.5f, knobCy), r, limOn, false, cw);
                knob(dl, LVC_LIMREL, "RELEASE", ImVec2(kx0 + cw * 1.5f, knobCy), r, relOn, false, cw);
            }
            else if (dynMode == 1)
            {
                const float cw = (lx1 - mx0) / 4.f;
                knob(dl, LVC_CMPTHR, "THRESH", ImVec2(mx0 + cw * 0.5f, knobCy), r, limOn, false, cw);
                knob(dl, LVC_CMPRATIO, "RATIO", ImVec2(mx0 + cw * 1.5f, knobCy), r, limOn, false, cw);
                knob(dl, LVC_CMPATT, "ATTACK", ImVec2(mx0 + cw * 2.5f, knobCy), r, limOn, false, cw);
                knob(dl, LVC_CMPREL, "RELEASE", ImVec2(mx0 + cw * 3.5f, knobCy), r, limOn, false, cw);
            }
            else
            {
                // the nine multiband controls (presets live in the MASTER plate)
                static const uint32_t ids[9] = { LVC_MBDEPTH, LVC_MBTIME, LVC_MBUP, LVC_MBDOWN, LVC_MBLOW, LVC_MBMID, LVC_MBHIGH, LVC_MBIN, LVC_MBOUT };
                static const char* const labels[9] = { "DEPTH", "TIME", "UP", "DOWN", "LOW", "MID", "HIGH", "IN", "OUT" };
                const float kx0 = mx0;
                const float cw = (lx1 - kx0) / 9.f;
                const float rr = std::min(r, cw * 0.36f);
                for (int k = 0; k < 9; ++k)
                    knob(dl, ids[k], labels[k], ImVec2(kx0 + cw * (k + 0.5f), knobCy), rr, limOn, k >= 4, cw);
            }
        }

        // ---- peak meter ----
        {
            // multiband mode shows the band display; clicking the screen flips to the output meter and back
            ImGui::PushID("meter");
            const ImVec2 ma(sx[kMeter] + 12.f * s, top - 2.f * s), mb(sx[kMeter + 1] - 12.f * s, bot + 2.f * s);
            if (dynMode == 2 && ! mbShowOutput)
            {
                mbDisplay(dl, ma, mb, limOn);
                ImGui::SetCursorScreenPos(ma);
                if (ImGui::InvisibleButton("##mbview", mb - ma))
                    mbShowOutput = true;
                if (ImGui::IsItemHovered())
                    tooltip("Multiband bands: level, upward / downward zones and gain per band.\nClick for the output meter.");
            }
            else
            {
                rackMeter(dl, ma, mb, limOn);
                if (dynMode == 2 && ImGui::IsItemClicked())
                    mbShowOutput = false;
            }
            ImGui::PopID();
        }

        // ---- output: makeup, dry / wet, and where the dry / wet sits ----
        {
            const float ox0 = sx[kOutput], ox1 = sx[kOutput + 1];
            sectionLabel(kOutput, "OUTPUT");
            const float selW = 96.f * s;
            const float kx1 = ox1 - selW - 6.f * s;
            const float cw = (kx1 - ox0) * 0.5f;
            knob(dl, LVC_MAKEUP, "MAKEUP", ImVec2(ox0 + cw * 0.5f, knobCy), r, true, false, cw);
            if (ImGui::IsItemHovered())
                tooltip("Output gain after the limiter, to bring the level back up.\n"
                        "A boost here can go past the limiter's ceiling.");
            knob(dl, LVC_MIX, "DRY / WET", ImVec2(ox0 + cw * 1.5f, knobCy), r, true, false, cw);
            text(dl, fSmall, ImVec2(kx1 + 6.f * s, top), U32(P.textFaint), "MIX POINT");
            static const char* const pos[2] = { "PRE LIMIT", "POST LIMIT" };
            static const char* const posTips[2] = {
                "PRE: the dry/wet mix goes through the master filters, limiter and makeup",
                "POST: only the wet signal is filtered, limited and made up;\n"
                "the untouched dry is blended in afterwards (delayed to stay in time)" };
            rackSelector(dl, LVC_MIXPOS, pos, 2, ImVec2(kx1 + 2.f * s, top + fs(fSmall) + 6.f * s),
                         ImVec2(ox1 - 4.f * s, top + fs(fSmall) + 6.f * s + 40.f * s), true, posTips);
        }
    }

    // ---- Spectral Pitchmap panel ----

    // DRY = what the region holds, TUNED = what was moved (fixed hues so the legend always means the same)
    ImVec4 chromaDryCol() const  { return P.dark ? hex(0xFFFFFF) : hex(0x000000); } // neutral: what the region holds
    ImVec4 chromaTuneCol() const { return P.b; }

    // pitch classes the pitchmap is using: what the DSP reports, or the key / scale when there is no live state
    uint16_t chromaMask() const
    {
        if (vis != nullptr)
            return static_cast<uint16_t>(vis->chromaMask.load(std::memory_order_relaxed));
        return lvcScalePitchClasses(static_cast<int>(pv[LVC_CHSCALE] + 0.5f), static_cast<int>(pv[LVC_CHKEY] + 0.5f),
                                    static_cast<uint16_t>(pv[LVC_CHCUSTOM]) & 0x0FFF);
    }

    // One octave keyboard. In Custom mode a click toggles that note in the scale (relative to KEY);
    // in-key notes are lit and held MIDI notes are ringed.
    void drawKeyboard(ImDrawList* dl, ImVec2 a, ImVec2 b, bool on)
    {
        static const int whitePc[7] = { 0, 2, 4, 5, 7, 9, 11 };
        static const int blackPc[5] = { 1, 3, 6, 8, 10 };
        static const int blackAfter[5] = { 0, 1, 3, 4, 5 }; // white key index the black key sits after
        const float ww = (b.x - a.x) / 7.f, bkw = ww * 0.62f, bkh = (b.y - a.y) * 0.6f;
        const uint16_t mask = chromaMask();
        const uint32_t held = vis != nullptr ? vis->chromaHeld.load(std::memory_order_relaxed) : 0u;
        const int key = static_cast<int>(pv[LVC_CHKEY] + 0.5f);
        const int scaleIdx = static_cast<int>(pv[LVC_CHSCALE] + 0.5f);
        const bool customEdit = lvcFamilyOfScale(scaleIdx) == kLvcCustomFamily;
        const bool midi = DISTRHO_PLUGIN_WANT_MIDI_INPUT && pv[LVC_CHMIDI] > 0.5f;
        const float alpha = on ? 1.f : 0.55f;

        ImGui::SetCursorScreenPos(a);
        ImGui::InvisibleButton("##chkeys", b - a);
        const bool hov = ImGui::IsItemHovered();
        int hoverPc = -1;
        if (hov)
        {
            const ImVec2 m = ImGui::GetIO().MousePos;
            if (m.y < a.y + bkh)
                for (int k = 0; k < 5; ++k)
                {
                    const float cx = a.x + ww * (blackAfter[k] + 1);
                    if (m.x >= cx - bkw * 0.5f && m.x <= cx + bkw * 0.5f) hoverPc = blackPc[k];
                }
            if (hoverPc < 0)
                hoverPc = whitePc[std::max(0, std::min(6, static_cast<int>((m.x - a.x) / ww)))];
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            char tip[192];
            if (customEdit)
                std::snprintf(tip, sizeof(tip), tr("Click to %s %s in the custom scale%s"),
                              tr((mask >> hoverPc) & 1u ? "remove" : "add"), LVC_KEY_NAMES[hoverPc],
                              tr(midi ? "  (MIDI mode: held notes choose the notes)" : ""));
            else
                std::snprintf(tip, sizeof(tip), tr("Root: %s (a blue line marks notes the pitchmap is moving sound to)%s"), LVC_KEY_NAMES[hoverPc],
                              tr(midi ? "  (MIDI mode: held notes choose the notes)" : ""));
            tooltip("%s", tip);
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && hoverPc >= 0)
        {
            if (customEdit)
            {
                // store intervals from KEY, like the built-in scales, so changing KEY transposes the custom scale
                const uint16_t rel = scaleIdx == kLvcCustomScale
                                   ? (static_cast<uint16_t>(pv[LVC_CHCUSTOM]) & 0x0FFF)
                                   : LVC_SCALES[lvcClampScale(scaleIdx)].mask;
                const int pc = (hoverPc - key + 12) % 12;
                const uint16_t next = static_cast<uint16_t>(rel ^ (1u << pc));
                if (scaleIdx != kLvcCustomScale)
                    setParamGesture(LVC_CHSCALE, static_cast<float>(kLvcCustomScale));
                setParamGesture(LVC_CHCUSTOM, static_cast<float>(next));
            }
            else
                setParamGesture(LVC_CHKEY, static_cast<float>(hoverPc));
        }

        // where the pitchmap is moving material to right now: a glow along the bottom of the key
        {
            float lv[12] = {};
            if (vis != nullptr)
                for (int n = 0; n < LiveCutVis::kChromaNotes; ++n)
                    lv[n % 12] = std::max(lv[n % 12], vis->chromaTuned[n]);
            const float fall = std::exp(-std::max(0.f, std::min(0.1f, ImGui::GetIO().DeltaTime)) * 5.f);
            for (int pc = 0; pc < 12; ++pc)
            {
                const float t = lv[pc] > 1e-6f ? std::max(0.f, std::min(1.f, (20.f * std::log10(lv[pc]) + 60.f) / 60.f)) : 0.f;
                chGlow[pc] = std::max(t, chGlow[pc] * fall);
            }
        }
        const float rr = 4.f * s;
        auto drawKey = [&](ImVec2 ka, ImVec2 kb, int pc, bool black) {
            const bool in = (mask >> pc) & 1u;
            const bool isRoot = pc == key && ! (midi && held != 0);
            const ImVec4 base = black ? (P.dark ? hex(0x1B1E2A) : hex(0x30343F)) : (P.dark ? hex(0xD6DAE4) : hex(0xFFFFFF));
            const ImDrawFlags rf = ImDrawFlags_RoundCornersBottom;
            if (isRoot)
                gradRectTheme(dl, ka, kb, rr, alpha, false, rf);
            else
                dl->AddRectFilled(ka, kb, U32(base, alpha), rr, rf);
            // out-of-key notes are shaded so the scale reads at a glance
            if (! in)
                dl->AddRectFilled(ka, kb, U32(black ? hex(0x000000) : hex(0x1A1D29), black ? 0.35f : (P.dark ? 0.55f : 0.30f)), rr, rf);
            if (pc == hoverPc)
                dl->AddRectFilled(ka, kb, U32(black ? hex(0xFFFFFF) : hex(0x000000), 0.12f), rr, rf);
            dl->AddRect(ka, kb, U32(hex(0x000000), P.dark ? 0.55f : 0.18f), rr, rf, 1.f);
            // in-key dot at the bottom of the key, held MIDI notes underlined
            const ImVec2 mc((ka.x + kb.x) * 0.5f, kb.y - 8.f * s);
            if (in && ! isRoot)
                dl->AddCircleFilled(mc, 2.6f * s, U32(black ? mix(P.a, hex(0xFFFFFF), 0.3f) : P.a, alpha), 12);
            if (isRoot)
                dl->AddCircleFilled(mc, 2.6f * s, U32(P.onAccent, alpha), 12);
            if ((held >> pc) & 1u || chGlow[pc] > 0.01f)
            {
                const float g = ((held >> pc) & 1u) ? 1.f : chGlow[pc];
                dl->AddRectFilled(ImVec2(ka.x + 2.f * s, kb.y - 4.f * s), ImVec2(kb.x - 2.f * s, kb.y - 1.f * s),
                                  U32(chromaTuneCol(), 0.25f + 0.75f * g), 1.5f * s);
            }
        };
        for (int k = 0; k < 7; ++k)
            drawKey(ImVec2(a.x + ww * k + 0.5f, a.y), ImVec2(a.x + ww * (k + 1) - 0.5f, b.y), whitePc[k], false);
        for (int k = 0; k < 5; ++k)
        {
            const float cx = a.x + ww * (blackAfter[k] + 1);
            drawKey(ImVec2(cx - bkw * 0.5f, a.y), ImVec2(cx + bkw * 0.5f, a.y + bkh), blackPc[k], true);
        }
    }

    // Compact dropdown used by the pitchmap's KEY / SCALE / MODE controls.
    bool dropdown(ImDrawList* dl, const char* id, const char* label, const char* value,
                  ImVec2 a, ImVec2 b, bool enabled, const char* tip)
    {
        const float h = b.y - a.y, rr = h * 0.32f, pad = 8.f * s;
        const float al = enabled ? 1.f : 0.45f;
        inset(dl, a, b, rr);
        if (! enabled)
            dl->AddRectFilled(a, b, U32(P.inset, 0.55f), rr);
        ImGui::SetCursorScreenPos(a);
        const bool hit = ImGui::InvisibleButton(id, b - a);
        const bool hov = enabled && ImGui::IsItemHovered();
        if (hov)
        {
            dl->AddRectFilled(a, b, U32(P.text, 0.07f), rr);
            dl->AddRect(a, b, U32(withA(P.c, 0.6f)), rr, 0, 1.f);
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (tip != nullptr) tooltip("%s", tip);
        }
        text(dl, fSmall, ImVec2(a.x + pad, a.y + (h - fs(fSmall)) * 0.5f), U32(P.textDim, al), label);
        const float labelEnd = a.x + pad + textSize(fSmall, label).x + 4.f * s;
        const float chevX = b.x - pad, chevY = a.y + h * 0.5f;
        dl->AddTriangleFilled(ImVec2(chevX - 3.f * s, chevY - 1.f * s), ImVec2(chevX + 3.f * s, chevY - 1.f * s),
                              ImVec2(chevX, chevY + 2.5f * s), U32(P.textDim, al));
        const ImVec2 vs = textSize(fBold, value);
        dl->PushClipRect(ImVec2(labelEnd, a.y), ImVec2(chevX - 8.f * s, b.y), true);
        text(dl, fBold, ImVec2(chevX - 8.f * s - vs.x, a.y + (h - fs(fBold)) * 0.5f),
             U32(enabled ? P.text : P.textDim, al), value);
        dl->PopClipRect();
        return hit && enabled;
    }

    // List behind a dropdown. Returns true and fills selected when an option was clicked.
    bool dropdownPopup(const char* id, const char* title, const char* const* names, int count, int cur, int& selected)
    {
        bool changed = false;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.f * s, 8.f * s));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 10.f * s);
        if (ImGui::BeginPopup(id, ImGuiWindowFlags_NoMove))
        {
            ImDrawList* pdl = ImGui::GetWindowDrawList();
            const float w = 180.f * s, rh = 24.f * s;
            text(pdl, fSmall, ImGui::GetCursorScreenPos() + ImVec2(6.f * s, 2.f * s), U32(P.textDim), title);
            ImGui::Dummy(ImVec2(w, 22.f * s));
            for (int i = 0; i < count; ++i)
            {
                const ImVec2 o = ImGui::GetCursorScreenPos();
                ImGui::PushID(i);
                const bool hit = ImGui::InvisibleButton("##opt", ImVec2(w, rh));
                const bool hov = ImGui::IsItemHovered();
                ImGui::PopID();
                if (i == cur || hov)
                    pdl->AddRectFilled(o, ImVec2(o.x + w, o.y + rh), U32(i == cur ? P.a : P.text, i == cur ? 0.18f : 0.07f), 6.f * s);
                text(pdl, i == cur ? fBold : fBody, ImVec2(o.x + 8.f * s, o.y + rh * 0.5f - fs(fBody) * 0.5f - 1.f * s),
                     U32(i == cur || hov ? P.text : P.textDim), names[i]);
                if (hit)
                {
                    selected = i;
                    changed = true;
                    ImGui::CloseCurrentPopup();
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(2);
        return changed;
    }

    static void noteName(int note, char* buf, size_t sz)
    {
        std::snprintf(buf, sz, "%s%d", LVC_KEY_NAMES[((note % 12) + 12) % 12], static_cast<int>(std::floor(note / 12.0)) - 1);
    }

    // ---- pitchmap spectrum (top row): what the region holds and where it was moved; region edges drag ----
    void drawPitchmapView(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        const float top = panel(dl, a, b, "PITCHMAP");
        const bool on = pv[LVC_CHROMA] > 0.5f;
        const int key = static_cast<int>(pv[LVC_CHKEY] + 0.5f);
        const int scale = static_cast<int>(pv[LVC_CHSCALE] + 0.5f);
        {
            char buf[48];
            std::snprintf(buf, sizeof(buf), "%s %s", LVC_KEY_NAMES[key], tr(lvcModeLabel(scale)));
            for (char* c = buf; *c; ++c) *c = static_cast<char>(std::toupper(static_cast<unsigned char>(*c)));
            float x = b.x - 16.f * s;
            chip(dl, ImVec2(x, a.y + 12.f * s), on ? buf : "OFF", on ? P.b : P.textDim, x);
        }
        const ImVec2 ia(a.x + 14.f * s, top), ib(b.x - 14.f * s, b.y - 14.f * s);
        inset(dl, ia, ib, 10.f * s);
        crtAdd(ia, ib, 10.f * s);

        const float fMin = 30.f, fMax = 16000.f;
        const float lf = std::log(fMax / fMin);
        const float x0 = ia.x + 10.f * s, x1 = ib.x - 10.f * s, w = x1 - x0;
        const float yTop = ia.y + 36.f * s, yBot = ib.y - 20.f * s, hh = yBot - yTop; // below the legend and the edge tabs
        auto X = [&](float f) { return x0 + std::log(std::max(f, 1.f) / fMin) / lf * w; };
        auto F = [&](float x) { return fMin * std::exp((x - x0) / w * lf); };
        const float refHz = 440.f * std::pow(2.f, pv[LVC_CHTUNE] / 1200.f);
        auto noteHz = [&](int n) { return refHz * std::pow(2.f, (n - 69) / 12.f); };
        const uint16_t mask = chromaMask();

        // ---- input: region edges are draggable, double-click resets them ----
        const float lo = pv[LVC_CHLOW], hi = pv[LVC_CHHIGH];
        const float xLo = X(std::min(lo, hi)), xHi = X(std::max(lo, hi));
        ImGui::SetCursorScreenPos(ia);
        ImGui::InvisibleButton("##chspec", ib - ia);
        const bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
        const ImGuiIO& io = ImGui::GetIO();
        // the edge nearest the cursor is the one a click grabs (anywhere in the view, not only on the handle);
        // it is highlighted while hovering
        const int nearEdge = std::fabs(io.MousePos.x - xLo) <= std::fabs(io.MousePos.x - xHi) ? 0 : 1;
        const int hotEdge = hov && chRegionDrag < 0 ? nearEdge : -1;
        if (ImGui::IsItemActivated())
        {
            chRegionDrag = nearEdge;
            editParameter(chRegionDrag == 0 ? LVC_CHLOW : LVC_CHHIGH, true);
        }
        if (hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        {
            if (chRegionDrag >= 0)
                editParameter(chRegionDrag == 0 ? LVC_CHLOW : LVC_CHHIGH, false);
            chRegionDrag = -2; // ignore the rest of this press
            setParamGesture(LVC_CHLOW, LVC_DEFAULTS[LVC_CHLOW]);
            setParamGesture(LVC_CHHIGH, LVC_DEFAULTS[LVC_CHHIGH]);
        }
        else if (act && chRegionDrag >= 0)
        {
            // keep the edges a few semitones apart
            const float f = std::max(20.f, std::min(20000.f, F(io.MousePos.x)));
            if (chRegionDrag == 0)
                setParam(LVC_CHLOW, std::min(f, pv[LVC_CHHIGH] / 1.2f));
            else
                setParam(LVC_CHHIGH, std::max(f, pv[LVC_CHLOW] * 1.2f));
        }
        if (ImGui::IsItemDeactivated() || (chRegionDrag != -1 && ! act))
        {
            if (chRegionDrag >= 0)
                editParameter(chRegionDrag == 0 ? LVC_CHLOW : LVC_CHHIGH, false);
            chRegionDrag = -1;
        }
        if (hotEdge >= 0 || chRegionDrag >= 0)
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);

        dl->PushClipRect(ImVec2(ia.x + 1.f, ia.y + 1.f), ImVec2(ib.x - 1.f, ib.y - 1.f), true);

        // Dry harmonics are neutral (white in dark mode, black in light mode); tuned ones sweep the theme's
        // gradient from low to high frequencies.
        auto spec = [&](float x) { return P.grad((x - x0) / std::max(1.f, x1 - x0)); };
        auto dryAt = [&](float) { return chromaDryCol(); };
        auto tunedAt = [&](float x) { return spec(x); };

        // region: lit inside (flat, neutral: the gradient belongs to the tuned harmonics only), dimmed outside
        dl->AddRectFilled(ImVec2(xLo, yTop - 6.f * s), ImVec2(xHi, yBot), U32(P.text, P.dark ? 0.04f : 0.05f), 4.f * s);
        dl->AddRectFilled(ImVec2(ia.x, ia.y), ImVec2(xLo, ib.y), U32(P.inset, 0.35f));
        dl->AddRectFilled(ImVec2(xHi, ia.y), ImVec2(ib.x, ib.y), U32(P.inset, 0.35f));

        // the scale: a faint line on each in-key note, stronger on the root
        for (int n = 12; n < 128; ++n)
        {
            const float f = noteHz(n);
            if (f < fMin || f > fMax || ! ((mask >> (n % 12)) & 1u)) continue;
            const float x = X(f);
            const bool root = n % 12 == key;
            dl->AddLine(ImVec2(x, yTop), ImVec2(x, yBot), U32(root ? P.c : P.text, root ? 0.16f : 0.05f), 1.f);
        }

        // levels, smoothed for display
        const float fall = std::exp(-std::max(0.f, std::min(0.1f, io.DeltaTime)) * 5.f);
        const float semiPx = w / lf * std::log(2.f) / 12.f;
        const float barW = std::max(1.5f * s, std::min(5.f * s, semiPx * 0.55f));
        auto heightOf = [&](float lvl) { // -60 .. 0 dB
            return lvl > 1e-6f ? std::max(0.f, std::min(1.f, (20.f * std::log10(lvl) + 60.f) / 60.f)) : 0.f;
        };
        struct TunedBar { float x, h; };
        TunedBar tunedBars[LiveCutVis::kChromaNotes];
        int nTuned = 0;
        for (int n = 0; n < LiveCutVis::kChromaNotes; ++n)
        {
            const float vd = vis != nullptr ? vis->chromaDry[n] : 0.f;
            const float vt = vis != nullptr ? vis->chromaTuned[n] : 0.f;
            chDispDry[n] = std::max(vd, chDispDry[n] * fall);
            chDispTuned[n] = std::max(vt, chDispTuned[n] * fall);
            const float f = noteHz(n);
            if (f < fMin || f > fMax) continue;
            const float x = X(f);
            const float td = heightOf(chDispDry[n]), tt = heightOf(chDispTuned[n]);
            // dry: faint and flat, no glow
            if (td > 0.f)
                dl->AddRectFilled(ImVec2(x - barW * 0.5f, yBot - td * hh), ImVec2(x + barW * 0.5f, yBot),
                                  U32(dryAt(x), 0.10f + 0.25f * td), barW * 0.5f);
            if (tt > 0.f)
            {
                tunedBars[nTuned++] = { x, tt };
                const ImVec4 c = tunedAt(x);
                const float bw2 = barW * 0.75f;
                dl->AddRectFilled(ImVec2(x - bw2 * 0.5f, yBot - tt * hh), ImVec2(x + bw2 * 0.5f, yBot),
                                  U32(c, 0.75f + 0.25f * tt), bw2 * 0.5f);
            }
        }

        // tuned: bright, with an additive glow so they light up against the dry ones
        if (nTuned > 0)
        {
            lcdBeginGlow(dl);
            const float bw2 = barW * 0.75f;
            static const float grow[3] = { 1.5f, 3.5f, 7.f };
            static const float alpha[3] = { 0.30f, 0.14f, 0.06f };
            for (int i = 0; i < nTuned; ++i)
            {
                const ImVec4 c = tunedAt(tunedBars[i].x);
                const float x = tunedBars[i].x, tt = tunedBars[i].h;
                for (int g = 0; g < 3; ++g)
                {
                    const float e = grow[g] * s;
                    dl->AddRectFilled(ImVec2(x - bw2 * 0.5f - e, yBot - tt * hh - e), ImVec2(x + bw2 * 0.5f + e, yBot),
                                      U32(c, alpha[g] * (0.5f + 0.5f * tt)), bw2 * 0.5f + e);
                }
            }
            lcdEndGlow(dl);
        }

        // baseline + C labels (every other octave when the view is narrow)
        dl->AddLine(ImVec2(x0, yBot), ImVec2(x1, yBot), U32(P.textFaint, 0.6f), 1.f);
        const int step = semiPx * 12.f < 34.f * s ? 2 : 1;
        for (int oct = 1; oct <= 9; ++oct)
        {
            const float f = noteHz(12 * (oct + 1));
            if (f < fMin || f > fMax) continue;
            const float x = X(f);
            dl->AddLine(ImVec2(x, yBot), ImVec2(x, yBot + 3.f * s), U32(P.textFaint), 1.f);
            if (oct % step != 0) continue;
            char lb[8];
            std::snprintf(lb, sizeof(lb), "C%d", oct);
            textCentered(dl, fSmall, ImVec2(x, yBot + 3.f * s + fs(fSmall) * 0.5f + 1.f * s), U32(P.textFaint), lb);
        }

        // region edges with grab tabs
        for (int e = 0; e < 2; ++e)
        {
            const float x = e == 0 ? xLo : xHi;
            const bool hot = hotEdge == e || chRegionDrag == e;
            dl->AddLine(ImVec2(x, yTop - 6.f * s), ImVec2(x, yBot), U32(hot ? P.c : P.b, hot ? 1.f : 0.55f), hot ? 2.f * s : 1.f * s);
            dl->AddRectFilled(ImVec2(x - 4.f * s, yTop - 11.f * s), ImVec2(x + 4.f * s, yTop - 1.f * s),
                              U32(hot ? P.c : P.b, hot ? 1.f : 0.75f), 2.f * s);
        }

        // legend + region readout
        {
            const float ly = ia.y + 7.f * s;
            float lx = ia.x + 10.f * s;
            const float mid = (x0 + x1) * 0.5f;
            dl->AddCircleFilled(ImVec2(lx + 3.f * s, ly + fs(fSmall) * 0.5f + 1.f * s), 3.f * s, U32(dryAt(mid)), 12);
            text(dl, fSmall, ImVec2(lx + 10.f * s, ly), U32(P.textDim), "DRY");
            lx += 10.f * s + textSize(fSmall, "DRY").x + 12.f * s;
            dl->AddCircleFilled(ImVec2(lx + 3.f * s, ly + fs(fSmall) * 0.5f + 1.f * s), 3.f * s, U32(tunedAt(mid)), 12);
            text(dl, fSmall, ImVec2(lx + 10.f * s, ly), U32(P.textDim), "TUNED");
            char flo[24], fhi[24], buf[64];
            formatValue(LVC_CHLOW, std::min(lo, hi), flo, sizeof(flo));
            formatValue(LVC_CHHIGH, std::max(lo, hi), fhi, sizeof(fhi));
            std::snprintf(buf, sizeof(buf), "%s \xe2\x80\x93 %s", flo, fhi);
            textRight(dl, fSmall, ImVec2(ib.x - 10.f * s, ly), U32(hotEdge >= 0 || chRegionDrag >= 0 ? P.c : P.textDim), buf);
        }

        if (! on)
        {
            const char* msg = "PITCHMAP IS OFF";
            const ImVec2 ts = textSize(fBold, msg);
            const ImVec2 c((ia.x + ib.x) * 0.5f, (yTop + yBot) * 0.5f);
            dl->AddRectFilled(ImVec2(c.x - ts.x * 0.5f - 12.f * s, c.y - ts.y * 0.5f - 6.f * s),
                              ImVec2(c.x + ts.x * 0.5f + 12.f * s, c.y + ts.y * 0.5f + 6.f * s), U32(P.inset, 0.9f), 8.f * s);
            textCentered(dl, fBold, c, U32(P.textDim), msg);
        }
        dl->PopClipRect();

        // hover readout: the note under the cursor, or what an edge does
        const bool onHandle = std::fabs(io.MousePos.x - (nearEdge == 0 ? xLo : xHi)) < 7.f * s;
        if (hov && ! onHandle && ! act && io.MousePos.y > yTop && io.MousePos.y < yBot)
        {
            const int n = static_cast<int>(std::lround(69.f + 12.f * std::log2(F(io.MousePos.x) / refHz)));
            if (n >= 0 && n < LiveCutVis::kChromaNotes)
            {
                char nn[8], tip[96];
                noteName(n, nn, sizeof(nn));
                std::snprintf(tip, sizeof(tip), "%s  %.1f Hz%s", nn, noteHz(n), tr(((mask >> (n % 12)) & 1u) ? "  (in key)" : ""));
                tooltip("%s", tip);
            }
        }
        else if (hov && onHandle && ! act)
        {
            tooltip("Drag to set the %s edge of the region (click anywhere moves the nearest edge, double-click resets)",
                              tr(nearEdge == 0 ? "low" : "high"));
        }
    }

    void drawPitchmapPanel(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        const float top = panel(dl, a, b, "SPECTRAL PITCHMAP");
        if (panelDice(dl, "pitchmapdice", a, b))
            randomize(kDiceChroma);
        const float x0 = a.x + 16.f * s, x1 = b.x - 16.f * s;
        const float w = x1 - x0;
        const bool on = pv[LVC_CHROMA] > 0.5f;
        // the key / scale is also the delay's TUNE grid: it stays lit while the delay uses it
        const bool delayScale = pv[LVC_COMB] > 0.5f && pv[LVC_DLYTUNE] > 0.5f
                             && (pv[LVC_DLYMODE] < 0.5f || pv[LVC_DLYSYNC] < 0.5f);
        const bool keyLive = on || delayScale;

        // on / off, with the latency it adds
        float y = top - 4.f * s;
        {
            const int lat = vis != nullptr ? vis->chromaLatency.load(std::memory_order_relaxed) : 0;
            const float sr = vis != nullptr ? vis->sampleRate.load(std::memory_order_relaxed) : 44100.f;
            char buf[32];
            if (on && lat > 0)
                std::snprintf(buf, sizeof(buf), "+%.0f ms", 1000.f * lat / std::max(1.f, sr));
            else
                std::snprintf(buf, sizeof(buf), "%s", delayScale && ! on ? "DELAY SCALE" : "KEY");
            fxHeader(dl, x0, x1, y, buf, LVC_CHROMA);
            if (delayScale && ! on)
                dl->AddText(fBold, fs(fBold), ImVec2(x0, y + 2.f * s), U32(P.c), tr("DELAY SCALE"));
            const ImRect hr(ImVec2(x0, y), ImVec2(x1 - 44.f * s, y + 20.f * s));
            if (hr.Contains(ImGui::GetIO().MousePos))
            {
                if (on && lat > 0)
                    tooltip("Latency added by the pitchmap (reported to the host, which compensates it)");
                else if (delayScale)
                    tooltip("The delay's TUNE follows this key, scale and TUNE knob, also while the pitchmap is off");
            }
        }
        y += 26.f * s;

        // key / scale presets: three dropdowns. The piano editor only appears for Custom scales.
        const int key = static_cast<int>(pv[LVC_CHKEY] + 0.5f);
        const int scaleIdx = static_cast<int>(pv[LVC_CHSCALE] + 0.5f);
        const int family = lvcFamilyOfScale(scaleIdx);
        const int mode = lvcModeOfScale(scaleIdx);
        const float ddH = 24.f * s, ddGap = 6.f * s, ddW = (w - ddGap * 2.f) / 3.f;
        const ImVec2 ka(x0, y), kb(x0 + ddW, y + ddH);
        const ImVec2 sa(kb.x + ddGap, y), sb(sa.x + ddW, y + ddH);
        const ImVec2 ma(sb.x + ddGap, y), mb(ma.x + ddW, y + ddH);
        const bool modeEnabled = family == kLvcMajor || family == kLvcMelodicMinor;
        const char* modeName = mode >= 0 ? LVC_MODE_GROUPS[family].modes[mode] : lvcModeLabel(scaleIdx);
        if (dropdown(dl, "##chkeydrop", "KEY", LVC_KEY_NAMES[key], ka, kb, keyLive,
                     "Root note of the pitchmap scale"))
            ImGui::OpenPopup("##chkeypopup");
        if (dropdown(dl, "##chscaledrop", "SCALE", LVC_FAMILY_NAMES[family], sa, sb, keyLive,
                     "Scale family: Major, Melodic Minor, Pentatonic or Custom"))
            ImGui::OpenPopup("##chscalepopup");
        if (dropdown(dl, "##chmodedrop", "MODE", modeName, ma, mb, keyLive && modeEnabled,
                     modeEnabled ? "Mode of the selected scale family" : "Modes are not available for this scale"))
            ImGui::OpenPopup("##chmodedpopup");
        y += ddH + 9.f * s;

        // always shown: the notes of the selected key / scale / mode (editable in Custom)
        {
            const float kh = 40.f * s;
            drawKeyboard(dl, ImVec2(x0, y), ImVec2(x1, y + kh), keyLive);
            y += kh + 7.f * s;
        }

        int sel = 0;
        ImGui::SetNextWindowPos(ImVec2(ka.x, kb.y + 4.f * s));
        if (dropdownPopup("##chkeypopup", "KEY", LVC_KEY_NAMES, 12, key, sel))
            setParamGesture(LVC_CHKEY, static_cast<float>(sel));
        ImGui::SetNextWindowPos(ImVec2(sa.x, sb.y + 4.f * s));
        if (dropdownPopup("##chscalepopup", "SCALE", LVC_FAMILY_NAMES, kLvcFamilyCount, family, sel))
        {
            if (sel == kLvcCustomFamily)
            {
                // start the editor from the scale that is currently sounding
                const uint16_t cur = scaleIdx == kLvcCustomScale
                                   ? (static_cast<uint16_t>(pv[LVC_CHCUSTOM]) & 0x0FFF)
                                   : LVC_SCALES[lvcClampScale(scaleIdx)].mask;
                setParamGesture(LVC_CHCUSTOM, static_cast<float>(cur));
            }
            setParamGesture(LVC_CHSCALE, static_cast<float>(lvcScaleForMode(sel, 0)));
        }
        ImGui::SetNextWindowPos(ImVec2(ma.x, mb.y + 4.f * s));
        if (modeEnabled && dropdownPopup("##chmodedpopup", "MODE", LVC_MODE_GROUPS[family].modes,
                                         LVC_MODE_GROUPS[family].count, mode < 0 ? 0 : mode, sel))
            setParamGesture(LVC_CHSCALE, static_cast<float>(lvcScaleForMode(family, sel)));

        spectrumRangeSlider(dl, LVC_CHLOW, LVC_CHHIGH, "REGION", ImVec2(x0, y), w, on);
        y += 64.f * s;

        // tone
        const float cw4 = w / 4.f, r = 14.f * s;
        knob(dl, LVC_CHCOLOR, "COLOR", ImVec2(x0 + cw4 * 0.5f, y + r), r, on, false, cw4);
        knob(dl, LVC_CHPITCH, "PITCH", ImVec2(x0 + cw4 * 1.5f, y + r), r, on, true, cw4);
        knob(dl, LVC_CHTUNE, "TUNE", ImVec2(x0 + cw4 * 2.5f, y + r), r, keyLive, true, cw4);
        knob(dl, LVC_CHGAIN, "GAIN", ImVec2(x0 + cw4 * 3.5f, y + r), r, on, false, cw4);
        y += r * 2.f + 36.f * s;
        dl->AddLine(ImVec2(x0, y - 4.f * s), ImVec2(x1, y - 4.f * s), U32(P.panelBorder), 1.f);

        // spectral stage: morph and gate (each a switch over its knob), FFT size
        const float cw3 = w / 3.f;
        auto switched = [&](uint32_t sw, uint32_t kn, const char* label, float cx, const char* tip) {
            const float sScale = s;
            s = sScale * 0.8f; // compact switch: the regular toggle at 80 %
            const float tw = 38.f * s;
            toggle(dl, sw, ImVec2(cx - tw * 0.5f, y));
            s = sScale;
            if (ImGui::IsItemHovered())
                tooltip("%s", tip);
            knob(dl, kn, label, ImVec2(cx, y + 24.f * s + r), r, on && pv[sw] > 0.5f, false, cw3);
        };
        switched(LVC_CHMORPH, LVC_CHMORPHAMT, "MORPH", x0 + cw3 * 0.5f,
                 "Spectral morph: blends the processed magnitudes toward the dry ones (keeps the processed phase),\n"
                 "so the pitchmap's colour sits on the dry signal's transients and tails. Adds the FFT latency.");
        switched(LVC_CHGATE, LVC_CHGATETHR, "GATE", x0 + cw3 * 1.5f,
                 "Spectral gate: silences each processed bin while the same dry bin is under the threshold,\n"
                 "which shortens ringing and tails. Adds the FFT latency.");
        {
            const bool spec = pv[LVC_CHMORPH] > 0.5f || pv[LVC_CHGATE] > 0.5f;
            const float cx = x0 + cw3 * 2.5f, pw = std::min(cw3 - 6.f * s, 60.f * s), ph = 20.f * s;
            textCentered(dl, fSmall, ImVec2(cx, y + 8.f * s), U32(P.textDim, on ? 1.f : 0.6f), "FFT");
            static const char* const sizes[2] = { "512", "1024" };
            for (int k = 0; k < 2; ++k)
            {
                const ImVec2 pa(cx - pw * 0.5f, y + 20.f * s + k * (ph + 5.f * s));
                const bool cur = static_cast<int>(pv[LVC_CHFFT] + 0.5f) == k;
                ImGui::PushID(k);
                if (pillButton(dl, "##chfft", sizes[k], pa, ImVec2(pa.x + pw, pa.y + ph), cur, on && spec))
                    setParamGesture(LVC_CHFFT, static_cast<float>(k));
                ImGui::PopID();
                if (ImGui::IsItemHovered())
                    tooltip("FFT size of morph / gate: larger is cleaner, with more latency");
            }
        }
    }

    // Small line icons for the signal-flow blocks. The row uses the effect ids; fixed stages use their own range.
    static constexpr int kFlowIconIn = 100, kFlowIconDryWet = 101, kFlowIconFilters = 102,
                         kFlowIconLimit = 103, kFlowIconOut = 104;

    void drawFlowIcon(ImDrawList* dl, int kind, ImVec2 c, float r, ImU32 col)
    {
        const float th = std::max(1.f, 1.25f * s);
        auto pt = [&](float x, float y) { return ImVec2(c.x + x * r, c.y + y * r); };
        auto line = [&](ImVec2 p, ImVec2 q) { dl->AddLine(p, q, col, th); };

        switch (kind)
        {
            case kFxCrusher: // quantised staircase
            {
                const ImVec2 p[6] = { pt(-0.9f, 0.6f), pt(-0.3f, 0.6f), pt(-0.3f, 0.1f),
                                      pt(0.3f, 0.1f), pt(0.3f, -0.5f), pt(0.9f, -0.5f) };
                dl->AddPolyline(p, 6, col, 0, th);
                break;
            }
            case kFxComb: // decaying echo taps
                for (int k = 0; k < 3; ++k)
                {
                    const float x = (k - 1.f) * 0.6f, hh = 0.8f - 0.22f * k;
                    line(pt(x, -hh), pt(x, 0.7f));
                }
                break;
            case kFxFilter: // lowpass/highpass slope
            {
                const ImVec2 p[4] = { pt(-0.9f, 0.6f), pt(-0.35f, 0.6f), pt(0.25f, -0.6f), pt(0.9f, -0.6f) };
                dl->AddPolyline(p, 4, col, 0, th);
                break;
            }
            case kFxVerb: // ripples
                for (int k = 0; k < 3; ++k)
                    dl->AddCircle(c, r * (0.3f + 0.3f * k), col, 16, th);
                break;
            case kFxChroma: // note head, stem and flag
                dl->AddCircleFilled(pt(-0.35f, 0.45f), r * 0.28f, col, 10);
                line(pt(-0.07f, 0.45f), pt(-0.07f, -0.75f));
                line(pt(-0.07f, -0.75f), pt(0.55f, -0.5f));
                break;
            case kRouteSlice: // scissors
                line(pt(-0.7f, -0.6f), pt(0.7f, 0.6f));
                line(pt(-0.7f, 0.6f), pt(0.7f, -0.6f));
                dl->AddCircle(pt(-0.7f, -0.6f), r * 0.18f, col, 8, th);
                dl->AddCircle(pt(-0.7f, 0.6f), r * 0.18f, col, 8, th);
                break;
            case kFxTransient: // sharp attack over a flat body
            {
                const ImVec2 p[5] = { pt(-0.9f, 0.55f), pt(-0.25f, 0.45f), pt(0.05f, -0.8f),
                                      pt(0.35f, 0.5f), pt(0.9f, 0.55f) };
                dl->AddPolyline(p, 5, col, 0, th);
                break;
            }
            case kFlowIconIn:
            case kFlowIconOut:
                line(pt(-0.8f, 0.f), pt(0.45f, 0.f));
                dl->AddTriangleFilled(pt(0.85f, 0.f), pt(0.35f, -0.4f), pt(0.35f, 0.4f), col);
                break;
            case kFlowIconDryWet: // dry/wet split
                line(pt(-0.9f, 0.f), pt(-0.1f, 0.f));
                line(pt(-0.1f, 0.f), pt(0.8f, -0.6f));
                line(pt(-0.1f, 0.f), pt(0.8f, 0.6f));
                break;
            case kFlowIconFilters: // crossed high/low curves
                line(pt(-0.9f, 0.55f), pt(-0.1f, 0.55f));
                line(pt(-0.1f, 0.55f), pt(0.9f, -0.55f));
                line(pt(-0.9f, -0.55f), pt(0.1f, -0.55f));
                line(pt(0.1f, -0.55f), pt(0.9f, 0.55f));
                break;
            case kFlowIconLimit: // ceiling between two posts
                line(pt(-0.9f, -0.55f), pt(0.9f, -0.55f));
                line(pt(-0.55f, -0.55f), pt(-0.55f, 0.65f));
                line(pt(0.55f, -0.55f), pt(0.55f, 0.65f));
                line(pt(-0.9f, 0.65f), pt(0.9f, 0.65f));
                break;
        }
    }

    // Bottom signal-flow ribbon. The slicer and the five effects form one row that can be put in any order by dragging
    // (LVC_ROUTE); effects in front of the slicer process what it records. A click on any row block, without dragging,
    // switches that module on / off. IN and the stages after the row are shown for context, with the limiter toggleable.
    void drawSignalFlow(ImDrawList* dl, ImVec2 a, ImVec2 b)
    {
        static constexpr int kSlice = kRouteSlice;    // id of the slicer block in the movable row
        static constexpr int kRow = kFlowItems;       // slicer + four effects + pitchmap + transient shaper
        inset(dl, a, b, 8.f * s);
        text(dl, fSmall, ImVec2(a.x + 10.f * s, a.y + 3.f * s), U32(P.textFaint),
             "SIGNAL FLOW   \xc2\xb7   DRAG ANY BLOCK TO REORDER (EFFECTS BEFORE SLICE PROCESS WHAT IT RECORDS)   \xc2\xb7   CLICK A BLOCK TO SWITCH IT ON / OFF");

        int order[kRow];
        flowFromParams(pv, order);
        static const char* const names[kRow] = { "CRUSH", "DELAY", "FILTER", "REVERB", "PITCHMAP", "SLICE", "TRANSIENT" };
        static constexpr uint32_t toggleParam[kRow] = {
            LVC_CRUSHER, LVC_COMB, LVC_FILTER, LVC_REVERB, LVC_CHROMA, LVC_SLICER, LVC_TRANSIENT
        };
        const bool on[kRow] = {
            pv[LVC_CRUSHER] > 0.5f, pv[LVC_COMB] > 0.5f, pv[LVC_FILTER] > 0.5f, pv[LVC_REVERB] > 0.5f,
            pv[LVC_CHROMA] > 0.5f, pv[LVC_SLICER] > 0.5f, pv[LVC_TRANSIENT] > 0.5f
        };

        const int n = kRow + 5; // IN, the movable row, DRY/WET, HP/LP, LIMIT, OUT
        const float px = 12.f * s, gap = 12.f * s;
        const float y0 = a.y + 19.f * s, y1 = b.y - 6.f * s;
        const float bw = (b.x - a.x - px * 2.f - gap * (n - 1)) / n;
        auto slotX = [&](int i) { return a.x + px + i * (bw + gap) + bw * 0.5f; };
        static const char* const tailNames[4] = { "DRY/WET", "HP/LP", "LIMIT", "OUT" };

        // ---- persistent drag / animation state: members, so every plugin window has its own ----
        static_assert(kRow == kFlowRow, "flow state size");
        int& dragFx = flowDrag;
        int* preview = flowPreview;
        float* fxX = flowX;
        ImVec2& pressPos = flowPressPos;
        bool& movedSincePress = flowMoved;
        const ImGuiIO& io = ImGui::GetIO();

        auto posOf = [&](const int* arr, int id) {
            for (int i = 0; i < kRow; ++i) if (arr[i] == id) return i;
            return 0;
        };

        // start at the committed slots so the blocks never fly in from nowhere
        if (! flowReady)
        {
            for (int e = 0; e < kRow; ++e) fxX[e] = slotX(posOf(order, e) + 1);
            flowReady = true;
        }

        // ---- hit-test the displayed (animated) blocks: every block of the row can be dragged ----
        int hoverFx = -1;
        for (int e = 0; e < kRow; ++e)
            if (ImRect(fxX[e] - bw * 0.5f, y0, fxX[e] + bw * 0.5f, y1).Contains(io.MousePos))
                hoverFx = e;
        int hoverTail = -1;
        for (int i = kRow + 1; i < n; ++i)
            if (ImRect(slotX(i) - bw * 0.5f, y0, slotX(i) + bw * 0.5f, y1).Contains(io.MousePos))
                hoverTail = i;
        const bool hoverSlice = dragFx < 0 && hoverFx == kSlice;

        // the tail's limiter is the only fixed stage with a simple on/off switch
        if (dragFx < 0 && hoverTail == kRow + 3 && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            setParamGesture(LVC_LIMITER, pv[LVC_LIMITER] > 0.5f ? 0.f : 1.f);

        if (dragFx < 0 && hoverFx >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        {
            dragFx = hoverFx;
            std::memcpy(preview, order, sizeof(flowPreview));
            pressPos = io.MousePos;
            movedSincePress = false;
        }

        const int* shown = order;
        if (dragFx >= 0)
        {
            shown = preview;
            if (std::fabs(io.MousePos.x - pressPos.x) > 4.f * s || std::fabs(io.MousePos.y - pressPos.y) > 4.f * s)
                movedSincePress = true;
            // move the held block to the slot under the cursor; the others slide to make room.
            // Only Chroma may go in front of the slicer.
            int hoverPos = -1;
            for (int p = 0; p < kRow; ++p)
            {
                const float cx = slotX(p + 1);
                if (io.MousePos.x >= cx - bw * 0.5f && io.MousePos.x <= cx + bw * 0.5f)
                    hoverPos = p;
            }
            if (hoverPos >= 0 && movedSincePress)
            {
                const int from = posOf(preview, dragFx);
                if (from != hoverPos)
                {
                    const int held = preview[from];
                    if (from < hoverPos)
                        for (int j = from; j < hoverPos; ++j) preview[j] = preview[j + 1];
                    else
                        for (int j = from; j > hoverPos; --j) preview[j] = preview[j - 1];
                    preview[hoverPos] = held;
                }
            }
            // a release the host never delivered still ends the drag
            if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) || ! ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                if (movedSincePress)
                {
                    // the shaper's position is its own parameter; the other six form the route
                    int six[kRouteItems], j = 0, tp = 0;
                    for (int k = 0; k < kRow; ++k)
                    {
                        if (preview[k] == kFxTransient) tp = k;
                        else if (j < kRouteItems) six[j++] = preview[k];
                    }
                    setParamGesture(LVC_ROUTE, static_cast<float>(encodePerm(six, kRouteItems)));
                    setParamGesture(LVC_TRPOS, static_cast<float>(tp));
                }
                else
                {
                    // a click without a drag toggles whichever module was pressed
                    const uint32_t p = toggleParam[dragFx];
                    setParamGesture(p, pv[p] > 0.5f ? 0.f : 1.f);
                }
                dragFx = -1;
            }
        }

        // ---- animate each block toward its target centre ----
        const float t = 1.f - std::exp(-io.DeltaTime * 14.f);
        for (int e = 0; e < kRow; ++e)
        {
            const bool held = e == dragFx && movedSincePress;
            const float target = held
                ? std::max(slotX(1), std::min(slotX(kRow), io.MousePos.x)) // held block follows the cursor
                : slotX(posOf(shown, e) + 1);
            fxX[e] = held ? target : fxX[e] + (target - fxX[e]) * t;
        }

        // ---- connectors, drawn between the displayed centres of consecutive stages ----
        const float my = (y0 + y1) * 0.5f;
        auto centerX = [&](int i) {
            return (i >= 1 && i <= kRow) ? fxX[shown[i - 1]] : slotX(i);
        };
        for (int i = 0; i + 1 < n; ++i)
        {
            const float x0 = centerX(i) + bw * 0.5f + 2.f * s;
            const float x1 = centerX(i + 1) - bw * 0.5f - 2.f * s;
            if (x1 <= x0) continue;
            dl->AddLine(ImVec2(x0, my), ImVec2(x1, my), U32(P.textFaint, 0.7f), 1.5f * s);
            dl->AddTriangleFilled(ImVec2(x1, my), ImVec2(x1 - 5.f * s, my - 3.5f * s),
                                  ImVec2(x1 - 5.f * s, my + 3.5f * s), U32(P.textFaint, 0.7f));
        }

        // ---- blocks ----
        for (int i = 0; i < n; ++i)
        {
            const bool inRow = i >= 1 && i <= kRow;
            const int id = inRow ? shown[i - 1] : -1;
            const bool isFx = inRow && id != kSlice;
            const bool isLimiter = i == kRow + 3;
            const bool enabled = inRow ? on[id] : (isLimiter ? pv[LVC_LIMITER] > 0.5f : true);
            const float alpha = enabled ? 1.f : 0.42f;
            const float cx = centerX(i);
            const ImRect r(cx - bw * 0.5f, y0, cx + bw * 0.5f, y1);
            const bool isHover = dragFx < 0 && (inRow ? hoverFx == id : hoverTail == i);
            const bool isHeld = isFx && dragFx == id;

            ImU32 fill = U32(P.track, 0.75f);
            if (isFx) fill = U32(mix(P.a, P.b, 0.5f), 0.12f * alpha);
            dl->AddRectFilled(r.Min, r.Max, fill, 6.f * s);

            // enabled effects (and the limiter) get an outline; disabled stages are dimmed instead
            if ((isFx || isLimiter) && enabled)
            {
                const ImVec4 edge = isHeld ? P.c : (isHover ? P.b : mix(P.a, P.b, 0.5f));
                dl->AddRect(r.Min, r.Max, U32(edge, (isHeld || isHover) ? 1.f : 0.75f),
                            6.f * s, 0, (isHeld || isHover) ? 2.f * s : 1.f);
            }

            const char* label = inRow ? names[id] : (i == 0 ? "IN" : tailNames[i - kRow - 1]);
            const int iconKind = inRow ? id
                                       : (i == 0 ? kFlowIconIn : kFlowIconDryWet + (i - kRow - 1));
            const ImU32 ink = U32(enabled ? (isHover ? P.b : P.text) : P.textDim, alpha);
            const float iconR = 5.f * s;
            const float gap = 3.f * s;
            const float labelW = textSize(fSmall, label).x;
            const float groupW = iconR * 2.f + gap + labelW;
            const float groupX = cx - groupW * 0.5f;
            drawFlowIcon(dl, iconKind, ImVec2(groupX + iconR, r.GetCenter().y), iconR, ink);
            text(dl, fSmall, ImVec2(groupX + iconR * 2.f + gap, r.GetCenter().y - fs(fSmall) * 0.5f), ink, label);

            if (id == kSlice && (hoverSlice || dragFx == kSlice))
                dl->AddRect(r.Min, r.Max, U32(dragFx == kSlice ? P.c : P.b), 6.f * s, 0, 2.f * s);
        }

        if (hoverFx >= 0 && dragFx < 0)
            tooltip("%s: click to switch it %s, drag to reorder the chain\n"
                    "Before SLICE, effects process what the slicer records.",
                    names[hoverFx], on[hoverFx] ? "off" : "on");
        else if (hoverTail == kRow + 3 && dragFx < 0)
            tooltip("LIMIT: click to switch the limiter %s", pv[LVC_LIMITER] > 0.5f ? "off" : "on");
        if (dragFx >= 0 || hoverFx >= 0 || hoverTail == kRow + 3)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }

    void drawResizeGrip(ImDrawList* dl, float W, float H)
    {
        const float sz = 22.f * s;
        const ImVec2 a(W - sz, H - sz);
        ImGui::SetCursorScreenPos(a);
        ImGui::InvisibleButton("##resize", ImVec2(sz, sz));
        const bool hov = ImGui::IsItemHovered();
        const bool act = ImGui::IsItemActive();
        const ImGuiIO& io = ImGui::GetIO();

        if (ImGui::IsItemActivated())
        {
            resizing = true;
            resizeStartMouse = io.MousePos;
            resizeStartSize = ImVec2(W, H);
        }
        if (act)
        {
            const float minW = kMinW * static_cast<float>(hostScale), minH = kMinH * static_cast<float>(hostScale);
            const uint nw = static_cast<uint>(std::max(minW, resizeStartSize.x + io.MousePos.x - resizeStartMouse.x));
            const uint nh = static_cast<uint>(std::max(minH, resizeStartSize.y + io.MousePos.y - resizeStartMouse.y));
            if (nw != getWidth() || nh != getHeight())
                setSize(nw, nh);
        }
        if (ImGui::IsItemDeactivated())
        {
            resizing = false;
            saveSize();
        }

        const bool wantCursor = hov || act;
        if (wantCursor != cursorIsResize)
        {
            cursorIsResize = wantCursor;
            setCursor(wantCursor ? kMouseCursorUpLeftDownRight : kMouseCursorArrow);
        }

        const ImU32 col = (hov || act) ? U32(P.b) : U32(P.textFaint);
        for (int i = 1; i <= 3; ++i)
        {
            const float o = i * 5.f * s;
            dl->AddLine(ImVec2(W - 4.f * s - o, H - 4.f * s), ImVec2(W - 4.f * s, H - 4.f * s - o), col, 1.5f * s);
        }
    }

    // Fallback for OpenGL 3 / GLES hosts, which cannot use the fixed-function texture compositor below.
    void drawFrozenFallback(ImDrawList* dl)
    {
        const ImVec4 ice = P.dark ? hex(0x9EE3FF) : hex(0x2E86B7);
        const float strong = P.dark ? 0.11f : 0.065f;
        for (int k = 0; k < frostCount; ++k)
        {
            const ImRect& rc = frostRects[k];
            const float W = rc.GetWidth(), H = rc.GetHeight();
            dl->AddRectFilled(rc.Min, rc.Max, U32(ice, strong * 0.6f), frostRadius);
            for (int i = 0; i < 4; ++i)
            {
                const float g = i * 4.f * s;
                dl->AddRect(rc.Min + ImVec2(g, g), rc.Max - ImVec2(g, g), U32(ice, 0.12f - i * 0.025f),
                            std::max(0.f, frostRadius - g), 0, 1.f);
            }
            for (int i = 0; i < 40; ++i)
            {
                const uint32_t h1 = uint32_t(i + 1 + k * 101) * 2654435761u;
                const uint32_t h2 = h1 ^ 0x9E3779B9u;
                const float fx = 0.03f + 0.94f * static_cast<float>((h1 >> 9) & 0xFFFF) / 65535.f;
                const float fy = 0.05f + 0.90f * static_cast<float>((h2 >> 9) & 0xFFFF) / 65535.f;
                const float fr = static_cast<float>((h1 >> 25) & 0x7F) / 127.f;
                dl->AddCircleFilled(rc.Min + ImVec2(fx * W, fy * H), (0.5f + 1.4f * fr) * s, U32(ice, 0.05f + 0.07f * fr), 6);
            }
            drawSnowflake(dl, rc.Min + ImVec2(18.f * s, H - 18.f * s), 9.f * s, U32(ice, 0.30f), 1.f);
            drawSnowflake(dl, ImVec2(rc.Max.x - 18.f * s, rc.Max.y - 18.f * s), 9.f * s, U32(ice, 0.30f), 1.f);
        }
    }

#if !defined(DGL_USE_GLES2) && !defined(DGL_USE_GLES3) && !defined(DGL_USE_OPENGL3)
    // Runs inside ImGui's OpenGL renderer, after the whole frame has been drawn.
    static void frozenCallback(const ImDrawList*, const ImDrawCmd* cmd)
    {
        static_cast<HyperCutUI*>(cmd->UserCallbackData)->frozenApply();
    }

    // Periodic value-noise + Voronoi crystal edges. Both maps tile seamlessly, so the frost
    // can be scaled to the window without stretching or revealing a seam.
    void frostBuildTextures()
    {
        constexpr int N = 512;
        std::vector<uint8_t> base(N * N * 4), vein(N * N * 4);

        auto hash2 = [](int x, int y) -> float
        {
            uint32_t h = static_cast<uint32_t>(x) * 374761393u + static_cast<uint32_t>(y) * 668265263u;
            h = (h ^ (h >> 13)) * 1274126177u;
            return static_cast<float>((h ^ (h >> 16)) & 0xFFFFu) / 65535.f;
        };
        auto wrap = [](int v, int period) -> int
        {
            const int r = v % period;
            return r < 0 ? r + period : r;
        };
        auto smooth = [](float t) -> float
        {
            t = std::max(0.f, std::min(1.f, t));
            return t * t * (3.f - 2.f * t);
        };
        auto vnoise = [&](float x, float y, int period) -> float
        {
            const int xi = static_cast<int>(std::floor(x));
            const int yi = static_cast<int>(std::floor(y));
            const float fx = x - static_cast<float>(xi), fy = y - static_cast<float>(yi);
            const float u = smooth(fx), v = smooth(fy);
            const float a = hash2(wrap(xi, period),     wrap(yi, period));
            const float b = hash2(wrap(xi + 1, period), wrap(yi, period));
            const float c = hash2(wrap(xi, period),     wrap(yi + 1, period));
            const float d = hash2(wrap(xi + 1, period), wrap(yi + 1, period));
            const float top = a + (b - a) * u, bot = c + (d - c) * u;
            return top + (bot - top) * v;
        };
        auto fbm = [&](float u, float v, int freq) -> float
        {
            float sum = 0.f, amp = 0.5f, norm = 0.f;
            for (int o = 0; o < 4; ++o)
            {
                const int f = freq << o;
                sum += amp * vnoise(u * static_cast<float>(f), v * static_cast<float>(f), f);
                norm += amp;
                amp *= 0.5f;
            }
            return sum / norm;
        };
        auto worley = [&](float u, float v, int cells, float& f1, float& f2)
        {
            const float gx = u * static_cast<float>(cells), gy = v * static_cast<float>(cells);
            const int ix = static_cast<int>(std::floor(gx)), iy = static_cast<int>(std::floor(gy));
            f1 = f2 = 10.f;
            for (int oy = -1; oy <= 1; ++oy)
                for (int ox = -1; ox <= 1; ++ox)
                {
                    const int cx = ix + ox, cy = iy + oy;
                    const float px = static_cast<float>(cx) + hash2(wrap(cx, cells), wrap(cy, cells));
                    const float py = static_cast<float>(cy) + hash2(wrap(cx + 17, cells), wrap(cy + 31, cells));
                    const float dx = px - gx, dy = py - gy;
                    const float d = dx * dx + dy * dy;
                    if (d < f1) { f2 = f1; f1 = d; }
                    else if (d < f2) f2 = d;
                }
            f1 = std::sqrt(f1);
            f2 = std::sqrt(f2);
        };
        // Sparse condensation beads: bright rims with a slightly darker centre.
        auto droplets = [&](float u, float v, int cells) -> float
        {
            const float gx = u * static_cast<float>(cells), gy = v * static_cast<float>(cells);
            const int ix = static_cast<int>(std::floor(gx)), iy = static_cast<int>(std::floor(gy));
            float sum = 0.f;
            for (int oy = -1; oy <= 1; ++oy)
                for (int ox = -1; ox <= 1; ++ox)
                {
                    const int cx = ix + ox, cy = iy + oy;
                    const int wx = wrap(cx, cells), wy = wrap(cy, cells);
                    if (hash2(wx + 53, wy + 97) < 0.46f)
                        continue;
                    const float px = static_cast<float>(cx) + hash2(wx + 5, wy + 19);
                    const float py = static_cast<float>(cy) + hash2(wx + 29, wy + 7);
                    const float rr = 0.10f + 0.13f * hash2(wx + 11, wy + 41);
                    const float dx = px - gx, dy = py - gy;
                    const float d = std::sqrt(dx * dx + dy * dy);
                    const float rim = std::exp(-std::pow((d - rr) / 0.035f, 2.f));
                    const float core = std::exp(-std::pow(d / (rr * 0.72f), 2.f));
                    sum += rim * 0.42f + core * 0.18f;
                }
            return std::min(1.f, sum);
        };

        for (int y = 0; y < N; ++y)
            for (int x = 0; x < N; ++x)
            {
                const float u = (static_cast<float>(x) + 0.5f) / N;
                const float v = (static_cast<float>(y) + 0.5f) / N;

                // Domain-warped coordinates give the crystal edges a feathery, uneven shape
                // instead of the regular polygons a plain Voronoi diagram produces.
                const float wu = u + (fbm(u + 0.13f, v + 0.71f, 5) - 0.5f) * 0.045f;
                const float wv = v + (fbm(u + 0.67f, v + 0.23f, 5) - 0.5f) * 0.045f;
                const float cloud = fbm(wu, wv, 3);
                const float fine = fbm(wu + 0.37f, wv + 0.11f, 10);
                float f1, f2;
                worley(wu, wv, 7, f1, f2);

                const float edge = 1.f - smooth((f2 - f1 - 0.010f) / 0.085f);
                const float ridge = std::pow(1.f - std::fabs(2.f * fine - 1.f), 6.f);
                const float body = smooth((cloud - 0.38f) / 0.40f) * 0.42f;
                const float drop = droplets(u, v, 13);
                const float veins = edge * (0.30f + 0.70f * fine) + ridge * 0.38f;
                const float density = std::max(0.f, std::min(1.f, 0.04f + body + veins * 0.42f + drop * 0.18f));
                const float sparks = std::max(0.f, std::min(1.f,
                    edge * (0.35f + 0.65f * fine) * 0.75f + ridge * 0.30f + drop * 0.65f));

                const uint8_t db = static_cast<uint8_t>(density * 255.f);
                const uint8_t vb = static_cast<uint8_t>(sparks * 255.f);
                const int i = (y * N + x) * 4;
                for (int c = 0; c < 4; ++c) { base[i + c] = db; vein[i + c] = vb; }
            }

        auto upload = [N](const std::vector<uint8_t>& px) -> GLuint
        {
            GLuint tex = 0;
            glGenTextures(1, &tex);
            glBindTexture(GL_TEXTURE_2D, tex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, N, N, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
            return tex;
        };
        frostBaseTex = upload(base);
        frostVeinTex = upload(vein);
    }

    enum FrostLayer { kFrostTint, kFrostGlow, kFrostSpark };

    // Frost gathers at the window edges and corners. The middle stays almost clear so text and
    // controls remain readable; this is the main reason the earlier full-strength wash felt fake.
    static float frostEdge(float x, float y, float W, float H)
    {
        const float dx = std::min(x, W - x) / std::max(1.f, W * 0.22f);
        const float dy = std::min(y, H - y) / std::max(1.f, H * 0.24f);
        const float d = std::max(0.f, std::min(1.f, std::min(dx, dy)));
        return 1.f - d * d * (3.f - 2.f * d);
    }

    // Emit a rounded rectangle as GL triangles: the centre and side strips as grids (so per-vertex
    // effects keep their resolution) and each corner as a fan, so nothing lands outside the panel.
    template <typename Vert>
    static void frostRoundedRect(const ImRect& rc, float rad, Vert&& vert)
    {
        const float x0 = rc.Min.x, y0 = rc.Min.y, x1 = rc.Max.x, y1 = rc.Max.y;
        const float r = std::max(0.f, std::min(rad, std::min(x1 - x0, y1 - y0) * 0.5f));
        auto grid = [&](float ax, float ay, float bx, float by, int nx, int ny) {
            if (bx - ax <= 0.f || by - ay <= 0.f)
                return;
            for (int j = 0; j < ny; ++j)
                for (int i = 0; i < nx; ++i)
                {
                    const float xa = ax + (bx - ax) * i / nx, xb = ax + (bx - ax) * (i + 1) / nx;
                    const float ya = ay + (by - ay) * j / ny, yb = ay + (by - ay) * (j + 1) / ny;
                    vert(xa, ya); vert(xb, ya); vert(xb, yb);
                    vert(xa, ya); vert(xb, yb); vert(xa, yb);
                }
        };
        glBegin(GL_TRIANGLES);
        grid(x0 + r, y0, x1 - r, y1, 20, 10);       // centre column, full height
        grid(x0, y0 + r, x0 + r, y1 - r, 1, 10);     // left strip
        grid(x1 - r, y0 + r, x1, y1 - r, 1, 10);     // right strip
        const float cx[4] = { x0 + r, x1 - r, x1 - r, x0 + r };
        const float cy[4] = { y0 + r, y0 + r, y1 - r, y1 - r };
        const float a0[4] = { 3.14159265f, 4.71238898f, 0.f, 1.57079633f };
        constexpr int segs = 8;
        for (int k = 0; k < 4 && r > 0.f; ++k)
            for (int i = 0; i < segs; ++i)
            {
                const float t0 = a0[k] + 1.57079633f * i / segs, t1 = a0[k] + 1.57079633f * (i + 1) / segs;
                vert(cx[k], cy[k]);
                vert(cx[k] + std::cos(t0) * r, cy[k] + std::sin(t0) * r);
                vert(cx[k] + std::cos(t1) * r, cy[k] + std::sin(t1) * r);
            }
        glEnd();
    }

    void frostQuad(const ImRect& rc, float tile, float u0, float v0,
                   FrostLayer layer, const ImVec4& col, float amount)
    {
        const float W = rc.GetWidth(), H = rc.GetHeight();
        const float us = W / std::max(1.f, tile), vs = H / std::max(1.f, tile);
        frostRoundedRect(rc, frostRadius, [&](float gx, float gy)
        {
            const float x = gx - rc.Min.x, y = gy - rc.Min.y;
            const float e = frostEdge(x, y, W, H);
            if (layer == kFrostTint)
            {
                // Primary colour becomes the tint itself: white in the middle, cool at the rim.
                const float t = e * amount;
                glColor4f(1.f + (col.x - 1.f) * t,
                          1.f + (col.y - 1.f) * t,
                          1.f + (col.z - 1.f) * t, 1.f);
            }
            else
            {
                const float k = amount * (0.10f + 0.90f * e);
                glColor4f(col.x * k, col.y * k, col.z * k, 1.f);
            }
            glTexCoord2f(u0 + us * x / std::max(1.f, W), v0 + vs * y / std::max(1.f, H));
            glVertex2f(gx, gy);
        });
    }

    void frostPlainQuad(const ImRect& rc)
    {
        frostRoundedRect(rc, frostRadius, [](float x, float y) { glVertex2f(x, y); });
    }

    void frozenApply()
    {
        if (frostBaseTex == 0 || frostVeinTex == 0)
            frostBuildTextures();

        glDisable(GL_SCISSOR_TEST);
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);

        // 0. a stronger, uniform cool blue colour grade. This carries the "frozen" mood without
        //    relying on texture strength, so the texture itself can stay subtle.
        const ImVec4 grade = P.dark ? hex(0xA8C8F0) : hex(0xB9D7F3);
        glDisable(GL_TEXTURE_2D);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glColor4f(grade.x, grade.y, grade.z, 1.f);
        glBlendFunc(GL_DST_COLOR, GL_ZERO);
        for (int k = 0; k < frostCount; ++k)
            frostPlainQuad(frostRects[k]);
        glEnable(GL_TEXTURE_2D);

        // 1. cool multiply, weighted toward the rim. GL_CONSTANT supplies white; the per-vertex
        //    primary colour supplies the local tint, so the centre is left untouched.
        const ImVec4 tint = P.dark ? hex(0x8FC6E2) : hex(0x9BCBE3);
        const GLfloat white[4] = { 1.f, 1.f, 1.f, 1.f };
        glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, white);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_INTERPOLATE);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_CONSTANT);
        glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_COLOR);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PRIMARY_COLOR);
        glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE2_RGB, GL_TEXTURE);
        glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND2_RGB, GL_SRC_ALPHA);
        glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_PRIMARY_COLOR);
        glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        glBlendFunc(GL_DST_COLOR, GL_ZERO);
        glBindTexture(GL_TEXTURE_2D, frostBaseTex);
        for (int k = 0; k < frostCount; ++k)
            frostQuad(frostRects[k], 520.f * s, 0.13f + 0.31f * k, 0.47f, kFrostTint, tint, 0.397f);

        // 2. pale ice screen, with only a trace in the middle so controls stay legible.
        const ImVec4 ice = P.dark ? hex(0xD4F2FF) : hex(0xA9E2F7);
        const float screenAmt = P.dark ? 0.109f : 0.048f;
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
        glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_ALPHA);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PRIMARY_COLOR);
        glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
        glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_PRIMARY_COLOR);
        glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_COLOR);
        for (int k = 0; k < frostCount; ++k)
            frostQuad(frostRects[k], 430.f * s, 0.61f + 0.27f * k, 0.23f, kFrostGlow, ice, screenAmt);

        // 3. additive crystal/bead highlights, mostly in the corners and along the rim.
        const float sparkAmt = P.dark ? 0.064f : 0.035f;
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
        glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_MODULATE);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
        glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_RGB, GL_SRC_ALPHA);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_PRIMARY_COLOR);
        glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND1_RGB, GL_SRC_COLOR);
        glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
        glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_PRIMARY_COLOR);
        glTexEnvi(GL_TEXTURE_ENV, GL_OPERAND0_ALPHA, GL_SRC_ALPHA);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);
        glBindTexture(GL_TEXTURE_2D, frostVeinTex);
        for (int k = 0; k < frostCount; ++k)
            frostQuad(frostRects[k], 270.f * s, 0.29f + 0.37f * k, 0.83f, kFrostSpark, hex(0xE8F9FF), sparkAmt);

        // Leave the renderer in its normal state; the ResetRenderState callback does the same.
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glBindTexture(GL_TEXTURE_2D, 0);
        glEnable(GL_SCISSOR_TEST);
    }
#endif

    void saveSize()
    {
        const uint w = getWidth(), h = getHeight();
        if (w == lastSavedW && h == lastSavedH)
            return;
        lastSavedW = w;
        lastSavedH = h;
        persistPrefs();
    }

    // ----------------------------------------------------------------------------------------------------------------
    // CRT look for the visualisers

    void crtAdd(ImVec2 a, ImVec2 b, float rounding)
    {
        if (! crtEnabled || crtCount >= kCrtMax || b.x - a.x < 8.f || b.y - a.y < 8.f)
            return;
        crtRects[crtCount] = ImRect(a, b);
        crtRound[crtCount] = rounding;
        ++crtCount;
    }

    static void crtCallback(const ImDrawList*, const ImDrawCmd* cmd)
    {
        static_cast<HyperCutUI*>(cmd->UserCallbackData)->crtApply();
    }

    float crtRandom()
    {
        crtSeed ^= crtSeed << 13; crtSeed ^= crtSeed >> 17; crtSeed ^= crtSeed << 5;
        return static_cast<float>(crtSeed & 0xFFFFFF) / 16777216.f;
    }

    // the screen as a curved mesh: edges bow outwards, corners pulled in; vertex colour carries the vignette
    void crtMesh(const ImRect& r, float ox, float oy, float alpha, float bowX, float bowY)
    {
        const int nx = 28, ny = 16;
        const float cx = (r.Min.x + r.Max.x) * 0.5f + ox, cy = (r.Min.y + r.Max.y) * 0.5f + oy;
        const float hx = r.GetWidth() * 0.5f, hy = r.GetHeight() * 0.5f;
        const float ax = bowX / hx, ay = bowY / hy;
        auto vert = [&](int i, int j) {
            const float u = -1.f + 2.f * i / nx, v = -1.f + 2.f * j / ny;
            const float r2 = 0.5f * (u * u + v * v);
            const float vig = 1.f - 0.32f * r2 * r2;
            glColor4f(vig, vig, vig, alpha);
            glTexCoord2f((u + 1.f) * 0.5f, 1.f - (v + 1.f) * 0.5f);
            glVertex2f(cx + hx * u * (1.f - ax * v * v), cy + hy * v * (1.f - ay * u * u));
        };
        glBegin(GL_QUADS);
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i)
            {
                vert(i, j); vert(i + 1, j); vert(i + 1, j + 1); vert(i, j + 1);
            }
        glEnd();
    }

    void crtRoundedRect(const ImRect& r, float rad)
    {
        rad = std::min(rad, std::min(r.GetWidth(), r.GetHeight()) * 0.5f);
        const ImVec2 c[4] = { ImVec2(r.Max.x - rad, r.Max.y - rad), ImVec2(r.Min.x + rad, r.Max.y - rad),
                              ImVec2(r.Min.x + rad, r.Min.y + rad), ImVec2(r.Max.x - rad, r.Min.y + rad) };
        glBegin(GL_TRIANGLE_FAN);
        glVertex2f((r.Min.x + r.Max.x) * 0.5f, (r.Min.y + r.Max.y) * 0.5f);
        for (int k = 0; k <= 4; ++k)
            for (int j = 0; j <= 6; ++j)
            {
                const int q = k % 4;
                const float t = (q * 0.5f + j / 12.f) * IM_PI;
                glVertex2f(c[q].x + std::cos(t) * rad, c[q].y + std::sin(t) * rad);
                if (k == 4) break;
            }
        glEnd();
    }

    // runs inside ImGui's OpenGL 2 renderer (projection = ImGui coordinates), right after the visualisers
    void crtApply()
    {
       #if defined(DGL_USE_GLES2) || defined(DGL_USE_GLES3) || defined(DGL_USE_OPENGL3)
        crtCount = 0; // no fixed-function pipeline there: keep the plain look
       #else
        const ImGuiIO& io = ImGui::GetIO();
        const float fbx = io.DisplayFramebufferScale.x, fby = io.DisplayFramebufferScale.y;
        const int fbH = static_cast<int>(io.DisplaySize.y * fby + 0.5f);

        glDisable(GL_SCISSOR_TEST);
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
        glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

        if (crtNoise == 0)
        {
            // sparse bright specks: grain that reads as noise on a dark screen
            static unsigned char px[128 * 128];
            for (int i = 0; i < 128 * 128; ++i)
            {
                const float v = crtRandom();
                px[i] = static_cast<unsigned char>(255.f * v * v * v * v * v * v);
            }
            glGenTextures(1, &crtNoise);
            glBindTexture(GL_TEXTURE_2D, crtNoise);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, 128, 128, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, px);
        }

        const ImVec4 bezel = P.dark ? hex(0x030407) : hex(0xC9CED9);
        const float ghost = 0.42f;                 // share of the previous frame left on screen (phosphor decay)
        const float bowX = 5.f * s, bowY = 6.f * s; // curvature: how far the edge centres bulge past the corners

        for (int i = 0; i < crtCount; ++i)
        {
            const ImRect r = crtRects[i];
            const int x0 = static_cast<int>(std::floor(r.Min.x * fbx));
            const int yTop = static_cast<int>(std::floor(r.Min.y * fby));
            const int w = static_cast<int>(std::ceil(r.Max.x * fbx)) - x0;
            const int h = static_cast<int>(std::ceil(r.Max.y * fby)) - yTop;
            if (w <= 4 || h <= 4)
                continue;
            const int glY = fbH - (yTop + h);
            const ImRect rp(x0 / fbx, yTop / fby, (x0 + w) / fbx, (yTop + h) / fby); // the pixel-aligned rect
            CrtScreen& sc = crtScreens[i];
            if (sc.tex == 0)
                glGenTextures(1, &sc.tex);
            glBindTexture(GL_TEXTURE_2D, sc.tex);
            if (sc.w != w || sc.h != h)
            {
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
                sc.w = w;
                sc.h = h;
                sc.history = false;
            }

            // 1. ghosting: what was on screen last frame fades out over what is drawn now
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            if (sc.history)
            {
                glColor4f(1.f, 1.f, 1.f, ghost);
                glBegin(GL_QUADS);
                glTexCoord2f(0.f, 1.f); glVertex2f(rp.Min.x, rp.Min.y);
                glTexCoord2f(1.f, 1.f); glVertex2f(rp.Max.x, rp.Min.y);
                glTexCoord2f(1.f, 0.f); glVertex2f(rp.Max.x, rp.Max.y);
                glTexCoord2f(0.f, 0.f); glVertex2f(rp.Min.x, rp.Max.y);
                glEnd();
            }

            // 2. the frame (with its ghost) becomes the picture on the tube, and next frame's ghost
            glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, x0, glY, w, h);
            sc.history = true;

            // 3. tube: dark bezel, then the picture on a curved surface with a vignette
            glDisable(GL_TEXTURE_2D);
            glColor4f(bezel.x, bezel.y, bezel.z, 1.f);
            crtRoundedRect(rp, crtRound[i]);
            glEnable(GL_TEXTURE_2D);
            crtMesh(rp, 0.f, 0.f, 1.f, bowX, bowY);

            // 4. bloom: soft additive copies around the picture
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            static const float off[6][2] = { { 1.2f, 0.f }, { -1.2f, 0.f }, { 0.f, 1.2f }, { 0.f, -1.2f }, { 2.4f, 0.f }, { -2.4f, 0.f } };
            for (int k = 0; k < 6; ++k)
                crtMesh(rp, off[k][0] * s, off[k][1] * s, k < 4 ? 0.06f : 0.035f, bowX, bowY);

            glEnable(GL_SCISSOR_TEST);
            glScissor(x0, glY, w, h);

            // 5. scanlines
            glDisable(GL_TEXTURE_2D);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glColor4f(0.f, 0.f, 0.f, P.dark ? 0.24f : 0.10f);
            const float step = std::max(2.f, 3.f * s) / fby, lh = std::max(1.f, 1.f * s) / fby;
            glBegin(GL_QUADS);
            for (float y = rp.Min.y; y < rp.Max.y; y += step)
            {
                glVertex2f(rp.Min.x, y); glVertex2f(rp.Max.x, y);
                glVertex2f(rp.Max.x, y + lh); glVertex2f(rp.Min.x, y + lh);
            }
            glEnd();

            // 6. grain, a new pattern every frame
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, crtNoise);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            glColor4f(1.f, 1.f, 1.f, P.dark ? 0.06f : 0.035f);
            const float u0 = crtRandom(), v0 = crtRandom();
            const float us = rp.GetWidth() * fbx / 128.f, vs = rp.GetHeight() * fby / 128.f; // one texel per pixel
            glBegin(GL_QUADS);
            glTexCoord2f(u0, v0);           glVertex2f(rp.Min.x, rp.Min.y);
            glTexCoord2f(u0 + us, v0);      glVertex2f(rp.Max.x, rp.Min.y);
            glTexCoord2f(u0 + us, v0 + vs); glVertex2f(rp.Max.x, rp.Max.y);
            glTexCoord2f(u0, v0 + vs);      glVertex2f(rp.Min.x, rp.Max.y);
            glEnd();

            // 7. glass: a faint sheen across the top of the tube
            glDisable(GL_TEXTURE_2D);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE);
            glBegin(GL_QUADS);
            glColor4f(1.f, 1.f, 1.f, P.dark ? 0.045f : 0.08f); glVertex2f(rp.Min.x, rp.Min.y); glVertex2f(rp.Max.x, rp.Min.y);
            glColor4f(1.f, 1.f, 1.f, 0.f); glVertex2f(rp.Max.x, rp.Min.y + rp.GetHeight() * 0.35f); glVertex2f(rp.Min.x, rp.Min.y + rp.GetHeight() * 0.35f);
            glEnd();
            glEnable(GL_TEXTURE_2D);
            glDisable(GL_SCISSOR_TEST);
        }
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        crtCount = 0;
       #endif
    }

    // ----------------------------------------------------------------------------------------------------------------
    // Main frame

    void onImGuiDisplay() override
    {
        const float WFull = static_cast<float>(getWidth());
        const float H = static_cast<float>(getHeight());
        crtCount = 0;

        // preset browser is a fixed popup overlay with the v0.1 sidebar artwork; layout never shrinks
        const float W = WFull;

        // scale handling: rebuild fonts when the size settles
        s = computeScale();
        fontAdj = s / fontBuiltScale;
        if (std::fabs(fontAdj - 1.f) > 0.02f && ! resizing && ! ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            fontWantedScale = s;
            fontRebuildPending = true;
            repaint();
        }
        ImGui::GetStyle().PopupRounding = 12.f * s;

        // persist size changes made by the host once interaction ends (grip saves on release)
        ++framesSinceOpen;
        if (sizeDirty && ! resizing && ! ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            sizeDirty = false;
            saveSize();
        }

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(ImVec2(WFull, H));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));

        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove
                                     | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings
                                     | ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground;

        if (ImGui::Begin("##hypercut", nullptr, flags))
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            drawBackground(dl, WFull, H);

            const float pad = 16.f * s;
            const float gap = 12.f * s;

            // header
            drawHeader(dl, W, pad);
            const float headerBottom = pad + 52.f * s;

            // control row has a fixed design height; the signal-flow strip sits below the visualisers
            // the master rack (1U, full width) sits under the module row
            const float controlsH = 372.f * s;
            const float rackH = 100.f * s;
            const float flowH = 56.f * s;
            const float vizTop = headerBottom + gap;
            const float vizBottom = std::max(vizTop + 120.f * s, H - pad - rackH - controlsH - flowH - gap * 3.f);
            const float innerW = W - pad * 2.f;

            // capture buffer | live cuts | pitchmap spectrum
            const float vizW = innerW - gap * 2.f;
            const float leftW = vizW * 0.31f, midW = vizW * 0.43f;
            drawBufferView(dl, ImVec2(pad, vizTop), ImVec2(pad + leftW, vizBottom));
            // the freeze frost covers exactly these three panels
            frostRects[0] = ImRect(ImVec2(pad, vizTop), ImVec2(pad + leftW, vizBottom));
            frostRects[1] = ImRect(ImVec2(pad + leftW + gap, vizTop), ImVec2(pad + leftW + gap + midW, vizBottom));
            frostRects[2] = ImRect(ImVec2(pad + leftW + midW + gap * 2.f, vizTop), ImVec2(W - pad, vizBottom));
            frostCount = 3;
            frostRadius = 14.f * s;
            drawCutsView(dl, ImVec2(pad + leftW + gap, vizTop), ImVec2(pad + leftW + gap + midW, vizBottom));
            drawPitchmapView(dl, ImVec2(pad + leftW + midW + gap * 2.f, vizTop), ImVec2(W - pad, vizBottom));

            // CRT pass over the screens drawn so far (tooltips and popups come later, so they stay crisp)
            if (crtCount > 0)
            {
                dl->AddCallback(&HyperCutUI::crtCallback, this);
                dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
            }

            const float flowTop = vizBottom + gap;
            const float flowBot = flowTop + flowH;
            drawSignalFlow(dl, ImVec2(pad, flowTop), ImVec2(W - pad, flowBot));

            const float cTop = flowBot + gap;
            const float cBot = cTop + controlsH;
            // panels follow the default signal flow: shaper, pitchmap, filter, crush | slicer | delay, reverb
            const float avail = innerW - gap * 8.f;
            // design widths on the 1740 canvas
            static const float dw[9] = { 124.f, 220.f, 140.f, 132.f, 176.f, 184.f, 182.f, 148.f, 158.f };
            float dwSum = 0.f;
            for (float d : dw) dwSum += d;
            float wp[9];
            for (int k = 0; k < 9; ++k) wp[k] = avail * dw[k] / dwSum;
            float x = pad;
            drawTransientPanel(dl, ImVec2(x, cTop), ImVec2(x + wp[0], cBot));  x += wp[0] + gap;
            drawPitchmapPanel(dl, ImVec2(x, cTop), ImVec2(x + wp[1], cBot));   x += wp[1] + gap;
            drawFilterPanel(dl, ImVec2(x, cTop), ImVec2(x + wp[2], cBot));     x += wp[2] + gap;
            drawCrusherPanel(dl, ImVec2(x, cTop), ImVec2(x + wp[3], cBot));    x += wp[3] + gap;
            drawSequencePanel(dl, ImVec2(x, cTop), ImVec2(x + wp[4], cBot));   x += wp[4] + gap;
            drawAlgorithmPanel(dl, ImVec2(x, cTop), ImVec2(x + wp[5], cBot));  x += wp[5] + gap;
            drawShapePanel(dl, ImVec2(x, cTop), ImVec2(x + wp[6], cBot));      x += wp[6] + gap;
            drawDelayPanel(dl, ImVec2(x, cTop), ImVec2(x + wp[7], cBot));      x += wp[7] + gap;
            drawReverbPanel(dl, ImVec2(x, cTop), ImVec2(W - pad, cBot));

            // master output stage: a horizontal rack unit, like outboard gear under the modules
            drawMasterRack(dl, ImVec2(pad, H - pad - rackH), ImVec2(W - pad, H - pad));

            drawResizeGrip(dl, WFull, H);

            // keyboard shortcuts (when the host gives the plugin window keyboard focus)
            const ImGuiIO& kio = ImGui::GetIO();
            if (! kio.WantTextInput && (kio.KeyCtrl || kio.KeySuper))
            {
                if (ImGui::IsKeyPressed(ImGuiKey_Z, false))
                    kio.KeyShift ? redo() : undo();
                else if (ImGui::IsKeyPressed(ImGuiKey_Y, false))
                    redo();
            }
        }
        ImGui::End();
        ImGui::PopStyleVar(2);

        // Freeze pass over the visualiser panels only: they show the frozen loop, while the effect
        // modules and the master rack below stay live. Uses the foreground draw list so the frost
        // sits on top of the panels' own drawing; the legacy GL path composites procedural textures.
        if (pv[LVC_FREEZE] > 0.5f && frostCount > 0)
        {
            ImDrawList* fg = ImGui::GetForegroundDrawList();
           #if defined(DGL_USE_GLES2) || defined(DGL_USE_GLES3) || defined(DGL_USE_OPENGL3)
            drawFrozenFallback(fg);
           #else
            fg->AddCallback(&HyperCutUI::frozenCallback, this);
            fg->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
           #endif
        }

        // everything changed from the UI this frame becomes an undo step once the mouse is released
        commitUndo();
    }

    void onResize(const ResizeEvent& ev) override
    {
        UI::onResize(ev);
        if (framesSinceOpen > 30)
            sizeDirty = true;
        repaint();
    }

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HyperCutUI)
};

// --------------------------------------------------------------------------------------------------------------------

UI* createUI()
{
    return new HyperCutUI();
}

// --------------------------------------------------------------------------------------------------------------------

END_NAMESPACE_DISTRHO
