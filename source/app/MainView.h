// FIVE CLICK MIX — main window: five steps, transport, mixer / tracks / insight, strip editor
#pragma once
#include "InsertBar.h"

namespace fcm::app
{
class ChannelView;
class MixerView : public juce::Component
{
public: explicit MixerView (Controller&); ~MixerView() override; void rebuild(); void resized() override; void refresh(); void selectionChanged();
private: Controller& ctl; juce::Viewport view; juce::Component holder, fixed; juce::OwnedArray<ChannelView> tracks, buses;
};
class TrackView : public juce::Component, private juce::Timer
{
public: explicit TrackView (Controller&); ~TrackView() override; void rebuild(); void resized() override;
private: class Row; class Lane; void timerCallback() override; Controller& ctl; juce::Viewport view; juce::Component holder; juce::OwnedArray<Row> rows; std::unique_ptr<Lane> ruler; juce::TextButton sort { "Sort by instrument" };
};
class InsightView : public juce::Component
{
public: explicit InsightView (Controller&); void rebuild(); void resized() override; void paint (juce::Graphics&) override;
private: Controller& ctl; juce::TextEditor log; bool after = true; juce::TextButton toggle { "Showing: after mixing" };
};
class MainView : public juce::Component, public juce::FileDragAndDropTarget, private juce::ChangeListener, private juce::Timer
{
public:
    explicit MainView (Controller&); ~MainView() override; void paint (juce::Graphics&) override; void resized() override; bool keyPressed (const juce::KeyPress&) override; bool isInterestedInFileDrag (const juce::StringArray&) override { return true; } void filesDropped (const juce::StringArray& f, int, int) override; void showTab (int t); bool confirmDiscard (std::function<void()> then);
private:
    class StepButton; void changeListenerCallback (juce::ChangeBroadcaster*) override; void timerCallback() override; void rebuildEditor(); void chooseImport(); void importMenu(); bool couldConnect = false; void chooseOpen(); void chooseSave (bool as, std::function<void()> then = {}); void showExport(); void showAudio(); void fileMenu(); void updateSteps(); void chooseMixWith (int role); void showGuests();
    Controller& ctl; juce::TooltipWindow tips { this, 700 }; juce::OwnedArray<StepButton> steps; juce::TextButton fileBtn { "File" }, undoBtn { "Undo" }, redoBtn { "Redo" }, play { "Play" }, rewind { "|<" }, loop { "Loop" }, all { "Run all steps" }, cancel { "Cancel" }, exportBtn { "Export" }, mixEq { "EQ: Built-in" }, mixComp { "Comp: Built-in" }, connect { "Connect my DAW tracks" }, tabs[3] { juce::TextButton { "Mixer" }, juce::TextButton { "Tracks" }, juce::TextButton { "Insight" } }; juce::ComboBox direction; juce::Slider target; juce::Label readout, message; double progressValue = 0; juce::ProgressBar bar { progressValue };
    MixerView mixer; TrackView trackView; InsightView insight; InsertBar inserts; std::unique_ptr<juce::Component> editor; int editorFor = -2; int tab = 0; std::unique_ptr<juce::FileChooser> chooser; juce::uint32 structure = 0;
};
}
