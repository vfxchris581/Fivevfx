#include "ChannelStrip.h"
#include "Meters.h"

namespace fcm
{
void ChannelStrip::prepare (double sampleRate, int channels, bool oversample)
{
    fs = sampleRate; nch = channels; have = false;
    in.prepare (fs, 0.01); out.prepare (fs, 0.01); in.snap (1); out.snap (1);
    hp.prepare (fs, true); lpf.prepare (fs, false); gate.prepare (fs);
    for (auto& b : bands) b.prepare (fs);
    duck.prepare (fs); comp.prepare (fs); mb.prepare (fs); de.prepare (fs); tr.prepare (fs);
    color.prepare (fs, channels, oversample); img.prepare (fs);
}
void ChannelStrip::reset() noexcept
{
    hp.reset(); lpf.reset(); gate.reset(); for (auto& b : bands) b.reset(); duck.reset(); comp.reset(); mb.reset(); de.reset(); tr.reset(); color.reset(); img.reset(); msAcc = 0; silent = 0; asleep = false;
}
void ChannelStrip::snapAll() noexcept
{
    in.snap (in.target()); out.snap (out.target()); hp.snap(); lpf.snap(); gate.snap(); for (auto& b : bands) b.snapAll(); duck.snapAll(); comp.snap(); mb.snap(); de.snap(); tr.snap(); color.snap(); img.snap();
}
void ChannelStrip::pull (const ParamSet& p) noexcept
{
    seen = p.version();
    in.set (dbToGain (p.get (sp::trim)) * (p.on (sp::phase) ? -1 : 1));
    out.set (dbToGain (p.get (sp::outGain)));
    hp.set (p.on (sp::hpOn), p.get (sp::hpFreq), p.on (sp::hpSlope));
    lpf.set (p.on (sp::lpOn), p.get (sp::lpFreq), false);
    gate.set ({ p.on (sp::gateOn), p.get (sp::gateThr), p.get (sp::gateRange), p.get (sp::gateAtt), p.get (sp::gateHold), p.get (sp::gateRel), p.get (sp::gateScHp) });
    for (int b = 0; b < kEqBands; ++b)
    {
        auto g = [&] (sp::EqField f) { return (double) p.get (sp::eq (b, f)); };
        EqBandParams e; e.on = p.on (sp::eqOn) && p.on (sp::eq (b, sp::eOn)); e.type = (EqType) (int) g (sp::eType); e.freq = g (sp::eFreq); e.gain = g (sp::eGain); e.q = g (sp::eQ);
        e.route = (int) g (sp::eRoute); e.dyn = p.on (sp::eq (b, sp::eDynOn)); e.thr = g (sp::eDynThr); e.range = g (sp::eDynRange); e.attMs = g (sp::eDynAtt); e.relMs = g (sp::eDynRel);
        bands[b].set (e);
    }
    duckOn = p.on (sp::duckOn);
    EqBandParams d; d.on = d.dyn = duckOn; d.freq = p.get (sp::duckFreq); d.q = p.get (sp::duckQ); d.gain = 0; d.thr = p.get (sp::duckThr); d.range = p.get (sp::duckRange); d.attMs = p.get (sp::duckAtt); d.relMs = p.get (sp::duckRel);
    duck.set (d);
    comp.set ({ p.on (sp::compOn), p.get (sp::compThr), p.get (sp::compRatio), p.get (sp::compKnee), p.get (sp::compAtt), p.get (sp::compRel), p.on (sp::compAuto), p.on (sp::compRms), p.get (sp::compScHp), p.get (sp::compMakeup), p.get (sp::compMix) * 0.01 });
    MultibandComp::Params m; m.on = p.on (sp::mbOn); m.xlo = p.get (sp::mbXlo); m.xhi = p.get (sp::mbXhi); m.attMs = p.get (sp::mbAtt); m.relMs = p.get (sp::mbRel);
    for (int b = 0; b < 3; ++b) { m.thr[b] = p.get (sp::mbThrL + 3 * b); m.ratio[b] = p.get (sp::mbRatL + 3 * b); m.gain[b] = p.get (sp::mbGainL + 3 * b); }
    mb.set (m);
    de.set ({ p.on (sp::deOn), p.get (sp::deFreq), p.get (sp::deThr), p.get (sp::deRange) });
    tr.set ({ p.on (sp::trOn), p.get (sp::trAttack), p.get (sp::trSustain) });
    ColorStage::Params c; c.satOn = p.on (sp::satOn); c.type = (int) p.get (sp::satType); c.drive = p.get (sp::satDrive); c.mix = p.get (sp::satMix) * 0.01; c.exOn = p.on (sp::exOn); c.exFreq = p.get (sp::exFreq); c.exAmt = p.get (sp::exAmount) * 0.01;
    c.clipOn = p.on (sp::clipOn); c.clipCeil = p.get (sp::clipCeil); c.clipSoft = p.get (sp::clipSoft) * 0.01; color.set (c);
    img.set (p.on (sp::imgOn), p.get (sp::imgWidth) * 0.01, p.get (sp::imgMonoBelow));
    if (! have) { have = true; snapAll(); }
}

void ChannelStrip::process (double* L, double* R, int n, const double* keyL, const double* keyR, const ParamSet& p, StripMeters* m) noexcept
{
    if (! have || p.version() != seen) pull (p);
    if (nch == 1) R = nullptr;
    // Sleep: after a second of digital silence and a fully decayed output nothing can come out.
    bool zero = true; for (int i = 0; i < n && zero; ++i) zero = ! (L[i] < 0 || L[i] > 0) && (! R || ! (R[i] < 0 || R[i] > 0));
    silent = zero ? silent + n : 0;
    if (zero && asleep)
    {
        if (m) { msAcc = 0; m->outMs.store (0.0f, std::memory_order_relaxed); for (auto* a : { &m->compGr, &m->gateGr, &m->deGr, &m->duckGr, &m->clipGr, &m->mbGr[0], &m->mbGr[1], &m->mbGr[2] }) a->store (0.0f, std::memory_order_relaxed); }
        return;
    }
    asleep = false;
    float pin = 0, pl = 0, pr = 0, cg = 0, gg = 0, dg = 0, dk = 0, mg[3] { 0, 0, 0 }, cl = 0;
    const double msC = msCoef (150, fs);
    for (int o = 0; o < n; o += kCtl)
    {
        const int k = std::min (kCtl, n - o);
        double* l = L + o; double* r = R ? R + o : nullptr; double* io[2] = { l, r };
        const double g0 = in.get(), g1 = in.next();
        for (int c = 0; c < nch; ++c) for (int i = 0; i < k; ++i) { io[c][i] *= g0 + (g1 - g0) * (i + 1.0) / k; pin = std::max (pin, (float) std::abs (io[c][i])); }
        hp.process (io, nch, k); lpf.process (io, nch, k);
        gate.process (l, r, k);
        for (auto& b : bands) b.process (l, r, k, nullptr, nullptr);
        if (keyL) duck.process (l, r, k, keyL + o, keyR ? keyR + o : nullptr);
        comp.process (l, r, k); mb.process (l, r, k); de.process (l, r, k); tr.process (l, r, k);
        color.process (io, k);
        if (r) img.process (l, r, k);
        const double o0 = out.get(), o1 = out.next();
        for (int c = 0; c < nch; ++c) for (int i = 0; i < k; ++i)
        {
            io[c][i] *= o0 + (o1 - o0) * (i + 1.0) / k;
            auto& pk = c == 0 ? pl : pr; pk = std::max (pk, (float) std::abs (io[c][i]));
        }
        if (m)
        {
            for (int i = 0; i < k; ++i) { const double e = r ? 0.5 * (l[i] * l[i] + r[i] * r[i]) : l[i] * l[i]; msAcc = e + msC * (msAcc - e); }
            cg = std::max (cg, (float) comp.gainReductionDb()); gg = std::max (gg, (float) gate.attenuationDb()); dg = std::max (dg, (float) de.reductionDb()); dk = std::max (dk, (float) -duck.dynamicGainDb()); cl = std::max (cl, (float) color.clipDb());
            for (int b = 0; b < 3; ++b) mg[b] = std::max (mg[b], (float) mb.gainReductionDb (b));
        }
    }
    if (silent > (int64_t) fs && pl < 1.0e-9f && pr < 1.0e-9f) asleep = true;
    if (m)
    {
        atomicMax (m->inPeak, pin); atomicMax (m->outPeakL, pl); atomicMax (m->outPeakR, nch == 1 ? pl : pr);
        m->outMs.store ((float) msAcc, std::memory_order_relaxed); m->compGr.store (cg, std::memory_order_relaxed); m->gateGr.store (gg, std::memory_order_relaxed); m->deGr.store (dg, std::memory_order_relaxed);
        m->duckGr.store (dk, std::memory_order_relaxed); m->clipGr.store (cl, std::memory_order_relaxed); for (int b = 0; b < 3; ++b) m->mbGr[b].store (mg[b], std::memory_order_relaxed);
    }
}
}
