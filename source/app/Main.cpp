#include "MainView.h"

namespace fcm::app
{
class App : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override { return "FIVE CLICK MIX"; } const juce::String getApplicationVersion() override { return FCM_VERSION; } bool moreThanOneInstanceAllowed() override { return false; }
    void initialise (const juce::String& cmd) override { juce::LookAndFeel::setDefaultLookAndFeel (&theme); controller = std::make_unique<Controller>(); window = std::make_unique<Window> (*controller); openFromCommandLine (cmd); }
    void shutdown() override { window.reset(); controller.reset(); juce::LookAndFeel::setDefaultLookAndFeel (nullptr); }
    void systemRequestedQuit() override { if (window) window->closeButtonPressed(); else quit(); } void anotherInstanceStarted (const juce::String& cmd) override { openFromCommandLine (cmd); }
private:
    void openFromCommandLine (const juce::String& cmd) { const juce::File f (juce::File::getCurrentWorkingDirectory().getChildFile (cmd.unquoted())); if (cmd.isNotEmpty() && f.existsAsFile() && f.hasFileExtension ("fcmix")) window->view->confirmDiscard ([this, f] { controller->open (f); }); }
    struct Window : juce::DocumentWindow
    {
        explicit Window (Controller& c) : DocumentWindow ("FIVE CLICK MIX", ui::col::bg, allButtons), ctl (c) { setUsingNativeTitleBar (true); view = new MainView (c); setContentOwned (view, true); setResizable (true, true); setResizeLimits (1060, 740, 4000, 3000); if (auto* d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay()) { const auto a = d->userArea; centreWithSize (juce::jmin (1440, a.getWidth() - 20), juce::jmin (900, a.getHeight() - 50)); } setVisible (true); }
        void closeButtonPressed() override { if (ctl.busy()) { ctl.cancel(); return; } view->confirmDiscard ([] { juce::JUCEApplication::getInstance()->quit(); }); } MainView* view; Controller& ctl;
    };
    ui::Theme theme; std::unique_ptr<Controller> controller; std::unique_ptr<Window> window;
};
}
START_JUCE_APPLICATION (fcm::app::App)
