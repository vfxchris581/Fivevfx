#pragma once
#include "Processor.h"

namespace fcm::plug
{
class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor (Processor&); ~Editor() override; void paint (juce::Graphics&) override; void resized() override;
private:
    void timerCallback() override; Processor& proc; ui::Theme theme; juce::TooltipWindow tips { this, 700 }; std::unique_ptr<ui::StripEditor> strip; juce::ComboBox role, prio, dir, group; juce::TextButton listen { "Listen" }, build { "Build strip" }, balance { "Balance linked tracks" }; juce::ToggleButton low { "Low latency" }; juce::TextEditor info; juce::String shown; juce::Label title;
};
}
