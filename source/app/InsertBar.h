// FIVE CLICK MIX — the row of plug-in slots under the mixer for the selected channel
#pragma once
#include "Controller.h"

namespace fcm::app
{
/** Searchable list of the installed VST3 plug-ins, loading the chosen one. offerBuiltIn adds a first row; done then gets nullptr. */
juce::CallOutBox* choosePlugin (juce::Component& target, juce::LookAndFeel&, Controller&, bool offerBuiltIn, std::function<void (const juce::PluginDescription*)> done);
class InsertBar : public juce::Component
{
public:
    explicit InsertBar (Controller&); ~InsertBar() override; void show (int channelId); void refresh(); void resized() override; void paint (juce::Graphics&) override; void pick (int slot);
private:
    class Slot; void menu (int slot); void add (int slot, const juce::PluginDescription&); void askRole (int slot); InsertSlot* slot (int i) const; Controller& ctl; int id = -1; juce::OwnedArray<Slot> slots; juce::Component::SafePointer<juce::CallOutBox> box;
};
}
