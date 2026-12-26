// FIVE CLICK MIX — sets the knobs of somebody else's EQ or compressor.
// Nothing about a particular plug-in is known in advance: its controls are recognised by name and value text (source/host),
// and every setting is confirmed by sending sound through the plug-in and measuring what comes out.
#pragma once
#include "AutoMixer.h"

namespace fcm
{
struct DialResult { bool ok = false; std::string text; double achieved = 0; /* compressor: dB */ double color = 0; /* EQ: how far from flat it is by itself, dB */ };
/** Makes the plug-in's measured frequency response equal the strip's static EQ bands. */
DialResult dialEq (InsertProcessor& plug, const ParamSet& strip, double fs);
struct CompGoal { double ratio = 3, attackMs = 10, releaseMs = 120, reductionDb = 3; };
/** Turns the threshold (or input / peak-reduction knob) until the plug-in measurably compresses by the wanted amount, then evens out its level. */
DialResult dialComp (InsertProcessor& plug, const std::vector<double>& L, const std::vector<double>& R, const CompGoal& g, double fs);
/** All automatic slots of a channel. builtInComp: whether the strip wants compression and how much is measured from it unless given. */
void dialChannel (Channel& c, const AudioData& a, const TrackAnalysis& t, bool eq, bool comp, const CompGoal* goal, const std::string& scope, MixReport& r);
}
