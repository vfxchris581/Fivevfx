#include "Params.h"

namespace fcm
{
namespace
{
ParamInfo C (std::string id, std::string name, std::string sec, std::string unit, float mn, float mx, float def, bool lg = false)
{ ParamInfo p; p.id = std::move (id); p.name = std::move (name); p.section = std::move (sec); p.unit = std::move (unit); p.min = mn; p.max = mx; p.def = def; p.logScale = lg; return p; }
ParamInfo T (std::string id, std::string name, std::string sec, bool def = false)
{ auto p = C (std::move (id), std::move (name), std::move (sec), "", 0, 1, def ? 1.0f : 0.0f); p.kind = PKind::toggle; return p; }
ParamInfo Ch (std::string id, std::string name, std::string sec, std::vector<std::string> c, int def)
{ auto p = C (std::move (id), std::move (name), std::move (sec), "", 0, (float) c.size() - 1, (float) def); p.kind = PKind::choice; p.choices = std::move (c); return p; }

ParamLayout makeStrip()
{
    ParamLayout l;
    l.push_back (C ("trim", "Input Trim", "Input", "dB", -36, 36, 0));
    l.push_back (T ("phase", "Polarity Invert", "Input"));
    l.push_back (T ("hp_on", "High-Pass", "Filters"));
    l.push_back (C ("hp_freq", "HP Freq", "Filters", "Hz", 15, 1000, 30, true));
    l.push_back (Ch ("hp_slope", "HP Slope", "Filters", { "12 dB/oct", "24 dB/oct" }, 0));
    l.push_back (T ("lp_on", "Low-Pass", "Filters"));
    l.push_back (C ("lp_freq", "LP Freq", "Filters", "Hz", 1000, 20000, 18000, true));
    l.push_back (T ("gate_on", "Gate", "Gate"));
    l.push_back (C ("gate_thr", "Threshold", "Gate", "dB", -80, 0, -45));
    l.push_back (C ("gate_range", "Range", "Gate", "dB", 0, 80, 24));
    l.push_back (C ("gate_att", "Attack", "Gate", "ms", 0.05f, 50, 0.5f, true));
    l.push_back (C ("gate_hold", "Hold", "Gate", "ms", 1, 500, 40, true));
    l.push_back (C ("gate_rel", "Release", "Gate", "ms", 5, 1000, 120, true));
    l.push_back (C ("gate_schp", "Key HP", "Gate", "Hz", 20, 4000, 20, true));
    l.push_back (T ("eq_on", "EQ", "EQ", true));
    const float fr[kEqBands] = { 80, 250, 700, 2000, 5000, 10000 };
    for (int b = 0; b < kEqBands; ++b)
    {
        const std::string i = "eq" + std::to_string (b + 1) + "_", s = "EQ Band " + std::to_string (b + 1);
        const std::string n = "EQ" + std::to_string (b + 1) + " ";
        l.push_back (T (i + "on", n + "On", s, true));
        l.push_back (Ch (i + "type", n + "Type", s, { "Bell", "Low Shelf", "High Shelf" }, b == 0 ? 1 : b == kEqBands - 1 ? 2 : 0));
        l.push_back (C (i + "freq", n + "Freq", s, "Hz", 20, 20000, fr[b], true));
        l.push_back (C (i + "gain", n + "Gain", s, "dB", -18, 18, 0));
        l.push_back (C (i + "q", n + "Q", s, "", 0.2f, 12, b == 0 || b == kEqBands - 1 ? 0.707f : 1.0f, true));
        l.push_back (Ch (i + "route", n + "Route", s, { "Stereo", "Mid", "Side" }, 0));
        l.push_back (T (i + "dyn", n + "Dynamic", s));
        l.push_back (C (i + "dthr", n + "Dyn Threshold", s, "dB", -70, 0, -30));
        l.push_back (C (i + "drange", n + "Dyn Range", s, "dB", -18, 18, -6));
        l.push_back (C (i + "datt", n + "Dyn Attack", s, "ms", 0.5f, 200, 10, true));
        l.push_back (C (i + "drel", n + "Dyn Release", s, "ms", 10, 1500, 120, true));
    }
    l.push_back (T ("duck_on", "Duck", "Ducker"));
    l.push_back (C ("duck_freq", "Duck Freq", "Ducker", "Hz", 20, 12000, 60, true));
    l.push_back (C ("duck_q", "Duck Q", "Ducker", "", 0.2f, 6, 1, true));
    l.push_back (C ("duck_thr", "Duck Threshold", "Ducker", "dB", -70, 0, -30));
    l.push_back (C ("duck_range", "Duck Range", "Ducker", "dB", -18, 0, -5));
    l.push_back (C ("duck_att", "Duck Attack", "Ducker", "ms", 0.5f, 100, 2, true));
    l.push_back (C ("duck_rel", "Duck Release", "Ducker", "ms", 10, 1000, 90, true));
    l.push_back (T ("comp_on", "Compressor", "Compressor"));
    l.push_back (C ("comp_thr", "Threshold", "Compressor", "dB", -60, 0, -18));
    l.push_back (C ("comp_ratio", "Ratio", "Compressor", ":1", 1, 20, 3, true));
    l.push_back (C ("comp_knee", "Knee", "Compressor", "dB", 0, 24, 6));
    l.push_back (C ("comp_att", "Attack", "Compressor", "ms", 0.05f, 200, 10, true));
    l.push_back (C ("comp_rel", "Release", "Compressor", "ms", 10, 2000, 120, true));
    l.push_back (T ("comp_auto", "Auto Release", "Compressor", true));
    l.push_back (T ("comp_rms", "RMS Detect", "Compressor"));
    l.push_back (C ("comp_schp", "Key HP", "Compressor", "Hz", 20, 500, 20, true));
    l.push_back (C ("comp_makeup", "Makeup", "Compressor", "dB", -12, 24, 0));
    l.push_back (C ("comp_mix", "Mix", "Compressor", "%", 0, 100, 100));
    l.push_back (T ("mb_on", "Multiband", "Multiband"));
    l.push_back (C ("mb_xlo", "Low X-over", "Multiband", "Hz", 40, 1000, 180, true));
    l.push_back (C ("mb_xhi", "High X-over", "Multiband", "Hz", 1200, 12000, 3500, true));
    l.push_back (C ("mb_att", "Attack", "Multiband", "ms", 0.2f, 200, 15, true));
    l.push_back (C ("mb_rel", "Release", "Multiband", "ms", 10, 1000, 120, true));
    const char* bn[3] = { "low", "mid", "high" }; const char* bN[3] = { "Low", "Mid", "High" };
    for (int b = 0; b < 3; ++b)
    {
        l.push_back (C (std::string ("mb_thr_") + bn[b], std::string (bN[b]) + " Threshold", "Multiband", "dB", -60, 0, -20));
        l.push_back (C (std::string ("mb_ratio_") + bn[b], std::string (bN[b]) + " Ratio", "Multiband", ":1", 1, 10, 2, true));
        l.push_back (C (std::string ("mb_gain_") + bn[b], std::string (bN[b]) + " Gain", "Multiband", "dB", -12, 12, 0));
    }
    l.push_back (T ("de_on", "De-Esser", "De-Esser"));
    l.push_back (C ("de_freq", "Freq", "De-Esser", "Hz", 2000, 12000, 6000, true));
    l.push_back (C ("de_thr", "Sensitivity", "De-Esser", "dB", -30, 6, -8));
    l.push_back (C ("de_range", "Range", "De-Esser", "dB", 0, 18, 6));
    l.push_back (T ("tr_on", "Transient", "Transient"));
    l.push_back (C ("tr_att", "Attack", "Transient", "%", -100, 100, 0));
    l.push_back (C ("tr_sus", "Sustain", "Transient", "%", -100, 100, 0));
    l.push_back (T ("sat_on", "Saturation", "Saturation"));
    l.push_back (Ch ("sat_type", "Type", "Saturation", { "Tape", "Tube", "Console" }, 0));
    l.push_back (C ("sat_drive", "Drive", "Saturation", "dB", 0, 30, 6));
    l.push_back (C ("sat_mix", "Mix", "Saturation", "%", 0, 100, 100));
    l.push_back (T ("ex_on", "Exciter", "Exciter"));
    l.push_back (C ("ex_freq", "Freq", "Exciter", "Hz", 1000, 10000, 3500, true));
    l.push_back (C ("ex_amount", "Amount", "Exciter", "%", 0, 100, 20));
    l.push_back (T ("clip_on", "Clipper", "Clipper"));
    l.push_back (C ("clip_ceil", "Ceiling", "Clipper", "dB", -30, 0, -1));
    l.push_back (C ("clip_soft", "Softness", "Clipper", "%", 0, 100, 40));
    l.push_back (T ("img_on", "Stereo Image", "Imager"));
    l.push_back (C ("img_width", "Width", "Imager", "%", 0, 200, 100));
    l.push_back (C ("img_mono", "Mono Below", "Imager", "Hz", 20, 500, 20, true));
    l.push_back (C ("out_gain", "Output", "Output", "dB", -36, 36, 0));
    return l;
}
}
const ParamLayout& sp::layout() { static const ParamLayout l = makeStrip(); return l; }
const ParamLayout& mp::layout()
{
    static const ParamLayout l { C ("fader", "Fader", "Mixer", "dB", -90, 12, 0), C ("pan", "Pan", "Mixer", "", -100, 100, 0),
        T ("mute", "Mute", "Mixer"), T ("solo", "Solo", "Mixer"),
        C ("send_rev", "Reverb Send", "Mixer", "dB", -60, 6, -60), C ("send_dly", "Delay Send", "Mixer", "dB", -60, 6, -60) };
    return l;
}
const ParamLayout& rp::layout()
{
    static const ParamLayout l { C ("rev_decay", "Decay", "Reverb", "s", 0.2f, 12, 1.8f, true), C ("rev_size", "Size", "Reverb", "%", 20, 100, 60),
        C ("rev_pre", "Pre-Delay", "Reverb", "ms", 0, 200, 25), C ("rev_damp", "Damping", "Reverb", "Hz", 1000, 18000, 6500, true),
        C ("rev_lowcut", "Low Cut", "Reverb", "Hz", 20, 1000, 180, true), C ("rev_highcut", "High Cut", "Reverb", "Hz", 1500, 20000, 10000, true),
        C ("rev_width", "Width", "Reverb", "%", 0, 100, 100), C ("rev_mod", "Modulation", "Reverb", "%", 0, 100, 30) };
    return l;
}
const ParamLayout& dp::layout()
{
    static const ParamLayout l { C ("dly_time", "Time", "Delay", "ms", 10, 2000, 375, true), C ("dly_fb", "Feedback", "Delay", "%", 0, 90, 28),
        C ("dly_lowcut", "Low Cut", "Delay", "Hz", 20, 2000, 250, true), C ("dly_highcut", "High Cut", "Delay", "Hz", 1000, 20000, 5000, true),
        T ("dly_pp", "Ping-Pong", "Delay", true), C ("dly_width", "Width", "Delay", "%", 0, 100, 80) };
    return l;
}
const ParamLayout& lp::layout()
{
    static const ParamLayout l { T ("lim_on", "Limiter", "Limiter", true), C ("lim_gain", "Drive", "Limiter", "dB", -12, 30, 0),
        C ("lim_ceil", "Ceiling", "Limiter", "dBTP", -12, 0, -1), C ("lim_rel", "Release", "Limiter", "ms", 20, 1000, 200, true),
        T ("lim_tp", "True Peak", "Limiter", true) };
    return l;
}
}
