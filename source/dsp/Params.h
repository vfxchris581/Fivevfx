// FIVE CLICK MIX — parameter model shared by engine, session, automatic mixer, plug-in and UI.
//
// Every processor is controlled by a flat ParamSet described by a ParamLayout, so saving,
// undo, DAW automation, the editor and the automatic mixer all operate on the same values.
#pragma once
#include "Common.h"
#include <memory>
#include <string>

namespace fcm
{
enum class PKind { continuous, toggle, choice };

struct ParamInfo
{
    std::string id, name, section, unit;
    float min = 0, max = 1, def = 0;
    PKind kind = PKind::continuous;
    bool logScale = false;
    std::vector<std::string> choices;

    float clamp (float v) const noexcept
    {
        if (! (v == v)) return def;
        v = clampv (v, min, max);
        return kind == PKind::continuous ? v : std::round (v);
    }
    float toNorm (float v) const noexcept
    {
        v = clampv (v, min, max);
        return logScale ? std::log (v / min) / std::log (max / min) : (v - min) / (max - min);
    }
    float fromNorm (float n) const noexcept
    {
        n = clampv (n, 0.0f, 1.0f);
        return clamp (logScale ? min * std::pow (max / min, n) : min + n * (max - min));
    }
};
using ParamLayout = std::vector<ParamInfo>;

class ParamSet
{
public:
    explicit ParamSet (const ParamLayout& l) : lay (l), v (l.size()) { reset(); }
    const ParamLayout& layout() const noexcept { return lay; }
    int size() const noexcept { return (int) lay.size(); }
    float get (int i) const noexcept { return v[(size_t) i].load (std::memory_order_relaxed); }
    bool on (int i) const noexcept { return get (i) > 0.5f; }
    void set (int i, float x) noexcept
    {
        x = lay[(size_t) i].clamp (x);
        if (v[(size_t) i].exchange (x, std::memory_order_relaxed) != x) ver.fetch_add (1, std::memory_order_release);
    }
    void reset() noexcept { for (int i = 0; i < size(); ++i) set (i, lay[(size_t) i].def); ver.fetch_add (1); }
    uint32_t version() const noexcept { return ver.load (std::memory_order_acquire); }
    std::vector<float> snapshot() const { std::vector<float> s; for (int i = 0; i < size(); ++i) s.push_back (get (i)); return s; }
    void restore (const std::vector<float>& s) noexcept { for (int i = 0; i < size() && i < (int) s.size(); ++i) set (i, s[(size_t) i]); }
    int indexOf (const std::string& id) const { for (int i = 0; i < size(); ++i) if (lay[(size_t) i].id == id) return i; return -1; }
private:
    const ParamLayout& lay;
    std::vector<std::atomic<float>> v;
    std::atomic<uint32_t> ver { 1 };
};

constexpr int kEqBands = 6;

namespace sp // ---- channel strip ----
{
enum EqField { eOn, eType, eFreq, eGain, eQ, eRoute, eDynOn, eDynThr, eDynRange, eDynAtt, eDynRel, eFieldCount };
enum Id
{
    trim, phase,
    hpOn, hpFreq, hpSlope, lpOn, lpFreq,
    gateOn, gateThr, gateRange, gateAtt, gateHold, gateRel, gateScHp,
    eqOn, eqBase, eqEnd = eqBase + kEqBands * eFieldCount,
    duckOn = eqEnd, duckFreq, duckQ, duckThr, duckRange, duckAtt, duckRel,
    compOn, compThr, compRatio, compKnee, compAtt, compRel, compAuto, compRms, compScHp, compMakeup, compMix,
    mbOn, mbXlo, mbXhi, mbAtt, mbRel, mbThrL, mbRatL, mbGainL, mbThrM, mbRatM, mbGainM, mbThrH, mbRatH, mbGainH,
    deOn, deFreq, deThr, deRange,
    trOn, trAttack, trSustain,
    satOn, satType, satDrive, satMix, exOn, exFreq, exAmount, clipOn, clipCeil, clipSoft,
    imgOn, imgWidth, imgMonoBelow,
    outGain,
    count
};
inline int eq (int band, EqField f) noexcept { return eqBase + band * eFieldCount + f; }
const ParamLayout& layout();
}
namespace mp { enum Id { fader, pan, mute, solo, sendRev, sendDly, count }; const ParamLayout& layout(); }                       // mixer channel
namespace rp { enum Id { decay, size, predelay, damp, lowCut, highCut, width, mod, count }; const ParamLayout& layout(); }        // reverb
namespace dp { enum Id { timeMs, feedback, lowCut, highCut, pingPong, width, count }; const ParamLayout& layout(); }              // delay
namespace lp { enum Id { on, gain, ceiling, release, truePeak, count }; const ParamLayout& layout(); }                            // master limiter
}
