// FIVE CLICK MIX — application state: session, engine, audio device, undo, background steps
#pragma once
#include <deque>
#include "../shared/AudioIO.h"
#include "DawLink.h"
#include "../host/PluginHost.h"
#include "../ui/StripEditor.h"

namespace fcm::app
{
class Controller : public juce::ChangeBroadcaster, private juce::AudioIODeviceCallback, private juce::Timer, private juce::Thread
{
public:
    enum Step { sImport, sAnalyse, sBuild, sMix, sFinalise };
    /** device: own sound card (the application). hosted: driven by a DAW (the plug-in). none: tests. */
    enum class Mode { none, device, hosted };
    explicit Controller (Mode m = Mode::device); ~Controller() override;

    std::shared_ptr<Session> session; std::unique_ptr<MixEngine> engine; juce::AudioDeviceManager devices; AppState app; MixReport report; UndoHistory undo; juce::File file; bool dirty = false; int selectedId = -1;

    // ---- the five steps (asynchronous; onDone runs on the message thread) ----
    void importFiles (const juce::Array<juce::File>& f); void run (Step s); void runAllRemaining(); void exportMix (const juce::File& f, ExportSettings e, bool stems); void cancel();
    bool busy() const { return working.load() || ! chores.empty() || capture != nullptr; } double progress() const { return prog.load(); } juce::String status() const { const juce::ScopedLock l (textLock); return statusText; }
    std::function<void (juce::String title, juce::String message)> onMessage;

    // ---- session ----
    void newSession(); void open (const juce::File& f); bool save (const juce::File& f); void structureChanged(); void removeTrack (int id); void moveTrack (int id, int delta); void sortByInstrument(); void setRole (int id, Role r); void setBus (int id, BusKind b); void rename (int id, const juce::String& n);
    void edit (const juce::String& label) { undo.push (*session, label.toStdString()); dirty = true; } bool doUndo(); bool doRedo(); std::shared_ptr<Channel> channel (int id) const; void select (int id) { if (selectedId != id) { selectedId = id; sendChangeMessage(); } }
    void togglePlay(); juce::String title() const; ui::SpectrumTap masterTap; int xruns() const { return devices.getXRunCount(); }
    static juce::Array<juce::File> expand (const juce::StringArray& paths); bool idle() const { return ! busy() && chainTo < 0 && jumpTo < 0; }
    // ---- the user's own VST3 plug-ins, in the insert slots of any channel ----
    juce::String addInsert (int ch, int slot, const juce::PluginDescription&); void removeInsert (int ch, int slot); void moveInsert (int ch, int from, int to); void setInsertRole (int ch, int slot, int role); void reloadInsert (int ch, int slot); void copyInsertToTracks (int ch, int slot);
    void setInsertAutomatic (int ch, int slot, bool automatic);
    /** "Mix with": the EQ (or compressor) that the five steps use on every track. nullptr = built-in. Returns what was found, or why it cannot be used. */
    struct Choice { bool ok; juce::String text; }; Choice mixWith (int role, const juce::PluginDescription*); juce::String mixWithName (int role) const;
    std::shared_ptr<host::Transport> transport { std::make_shared<host::Transport>() }; std::vector<std::shared_ptr<Channel>> allChannels() const; bool insertsLoading() const { return pendingInserts.load(); } int latency() const { return engine ? engine->latency() : 0; } std::function<void()> onLatencyChanged; void closePluginWindows();
    /** Gives every plug-in's offline copy the current settings, before rendering. Returns those that could not be copied. */
    juce::StringArray updateTwins();
    // ---- running inside a DAW ----
    const Mode mode; bool hosted() const { return mode == Mode::hosted; }
    void hostPrepare (double rate); void hostProcess (float* L, float* R, int n, bool hostPlaying, bool hasPosition, double hostSeconds, const float* const* live = nullptr) noexcept;
    // ---- live DAW tracks ----
    DawLink* daw = nullptr; std::atomic<bool> hasLiveInputs { false }; bool canConnect() const { return daw && daw->available(); } bool hasLive() const { for (auto& t : session->tracks) if (t->input > 0) return true; return false; } bool listening() const { return capture != nullptr; } void requestConnect() { wantConnect = true; } void requestDisconnect() { wantDisconnect = true; } void syncLive (const std::vector<LiveSource>& s); std::atomic<bool> hostPlaying { false }; std::atomic<double> hostSeconds { 0 };
    juce::String hostState(); void setHostState (const juce::String& s); bool hostStateLoading() const { const juce::ScopedLock l (stateLock); return pendingState.isNotEmpty(); } std::function<void()> onStateChanged; void setHostStart (double seconds) { app.hostStart = seconds; startSeconds = seconds; dirty = true; }
private:
    void prepareStep (Step s); void placeChosen (std::shared_ptr<Channel> c, int role); std::deque<std::pair<juce::String, std::function<void()>>> chores; size_t choreCount = 0, choreShown = 0; int healTicks = 0; std::function<void()> afterChores; juce::StringArray lostTwins; bool prepared = false, placedAny = false;
    void serviceInserts(); std::atomic<bool> pendingInserts { false }; juce::StringArray failedInserts; int toldLatency = -1;
    void beginListening(); void serviceListening(); void serviceDaw(); bool wantConnect = false, wantDisconnect = false, heardNow = false, sawPlay = false; int listenTicks = 0; std::vector<LiveSource> captured; std::unique_ptr<LiveCapture> capture; std::map<std::string, std::shared_ptr<Track>> parked; int parkedSteps = 0;
    void render (float* L, float* R, int n, double outRate, bool external, double songSeconds, const float* const* live = nullptr) noexcept; void serviceHost(); juce::uint64 stateStamp() const; std::atomic<double> hostRate { 0 }, startSeconds { 0 }; mutable juce::CriticalSection stateLock; juce::String pendingState, cachedState; juce::uint64 cachedStamp = 0; int ticks = 0; juce::SpinLock audioLock; double nextSeconds = -1; int64_t clock = 0; int jumpTo = -1; bool stateJob = false; std::unique_ptr<MixEngine> dying;
    struct Job { std::function<juce::String()> work; std::function<void()> done; }; void start (juce::String what, Job j); void run() override; void runOne (Step); void timerCallback() override; bool report_ (double p, const juce::String& s);
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int nOut, int n, const juce::AudioIODeviceCallbackContext&) override; void audioDeviceAboutToStart (juce::AudioIODevice*) override; void audioDeviceStopped() override {}
    void installSession (std::shared_ptr<Session>); int helpers() const;
    std::atomic<bool> working { false }, cancelled { false }; std::atomic<double> prog { 0 }; juce::CriticalSection textLock; juce::String statusText; Job job; int chainTo = -1; bool deviceOpen = false; double devRate = 0; std::vector<float> tmpL, tmpR, inL, inR; int inCount = 0; juce::Interpolators::WindowedSinc irL, irR; std::vector<std::shared_ptr<const AudioData>> prefetch; juce::CriticalSection prefetchLock; std::unique_ptr<juce::Thread> toucher; juce::String exportInfo; std::shared_ptr<MixSnapshot> restorePoint;
    JUCE_DECLARE_WEAK_REFERENCEABLE (Controller)
};

struct ChannelTarget : ui::ParamTarget
{
    ChannelTarget (Controller& c, std::shared_ptr<Channel> ch) : ctl (c), chan (std::move (ch)) {}
    const ParamSet& params() const override { return chan->strip; } void begin (int) override { if (depth++ == 0) ctl.edit ("Edit " + juce::String (chan->name)); } void set (int id, float v) override { chan->strip.set (id, v); } void end (int) override { depth = juce::jmax (0, depth - 1); }
    Controller& ctl; std::shared_ptr<Channel> chan; int depth = 0;
};
/** Same idea for the session-wide sets (reverb, delay, limiter) and the mixer section of a channel. */
struct SetTarget : ui::ParamTarget
{
    SetTarget (Controller& c, ParamSet& p, std::shared_ptr<void> k, juce::String n) : ctl (c), set_ (p), keep (std::move (k)), name (std::move (n)) {}
    const ParamSet& params() const override { return set_; } void begin (int) override { if (depth++ == 0) ctl.edit (name); } void set (int id, float v) override { set_.set (id, v); } void end (int) override { depth = juce::jmax (0, depth - 1); }
    Controller& ctl; ParamSet& set_; std::shared_ptr<void> keep; juce::String name; int depth = 0;
};
}
