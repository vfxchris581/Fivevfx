#include "MixProcessor.h"
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new fcm::plug::MixProcessor(); }
