// FIVE CLICK MIX — REAPER integration through its VST3 extension API.
// Connect builds ordinary REAPER routing (visible, editable, one undo step):
//   every track that feeds the master  --post-FX send-->  channels 3/4, 5/6 ... of a "FIVE CLICK MIX" track
// REAPER therefore keeps all tracks delay-compensated, and the routing is saved in the project.
#include "DawBridge.h"
JUCE_BEGIN_IGNORE_WARNINGS_GCC_LIKE ("-Wshadow-field-in-constructor", "-Wnon-virtual-dtor", "-Wunused-parameter", "-Wpedantic")
#include <pluginterfaces/base/ftypes.h>
#include <pluginterfaces/base/funknown.h>
#include <pluginterfaces/vst/ivsthostapplication.h>
namespace reaper
{
using namespace Steinberg; using INT_PTR = juce::pointer_sized_int; using uint32 = Steinberg::uint32;
#include "extern/reaper_vst3_interfaces.h"
DEF_CLASS_IID (IReaperHostApplication)
}
JUCE_END_IGNORE_WARNINGS_GCC_LIKE

namespace fcm::plug
{
namespace
{
struct MediaTrack; struct ReaProject;
struct Api
{
    int (*TrackFX_AddByName) (MediaTrack*, const char*, bool, int) = nullptr; void (*InsertTrackAtIndex) (int, bool) = nullptr; int (*CreateTrackSend) (MediaTrack*, MediaTrack*) = nullptr; bool (*RemoveTrackSend) (MediaTrack*, int, int) = nullptr; int (*GetTrackNumSends) (MediaTrack*, int) = nullptr; void* (*GetSetTrackSendInfo) (MediaTrack*, int, int, const char*, void*) = nullptr; bool (*SetTrackSendInfo_Value) (MediaTrack*, int, int, const char*, double) = nullptr;
    bool (*GetSetMediaTrackInfo_String) (MediaTrack*, const char*, char*, bool) = nullptr; double (*GetMediaTrackInfo_Value) (MediaTrack*, const char*) = nullptr; bool (*SetMediaTrackInfo_Value) (MediaTrack*, const char*, double) = nullptr; int (*CountTracks) (ReaProject*) = nullptr; MediaTrack* (*GetTrack) (ReaProject*, int) = nullptr; MediaTrack* (*GetMasterTrack) (ReaProject*) = nullptr; void (*Undo_BeginBlock2) (ReaProject*) = nullptr; void (*Undo_EndBlock2) (ReaProject*, const char*, int) = nullptr;
    bool (*TrackFX_SetPinMappings) (MediaTrack*, int, int, int, int, int) = nullptr; void (*TrackFX_Show) (MediaTrack*, int, int) = nullptr; void (*TrackFX_SetEnabled) (MediaTrack*, int, bool) = nullptr; int (*TrackFX_GetCount) (MediaTrack*) = nullptr; bool (*TrackFX_GetFXName) (MediaTrack*, int, char*, int) = nullptr; void (*OnPlayButton)() = nullptr; void (*OnStopButton)() = nullptr; void (*SetEditCurPos) (double, bool, bool) = nullptr; double (*GetCursorPosition)() = nullptr; double (*GetProjectLength) (ReaProject*) = nullptr;
    const char* (*GetExtState) (const char*, const char*) = nullptr; void (*SetExtState) (const char*, const char*, const char*, bool) = nullptr; int (*CountTrackMediaItems) (MediaTrack*) = nullptr; void (*TrackList_AdjustWindows) (bool) = nullptr; void (*PreventUIRefresh) (int) = nullptr;
    bool ok = false;
    void load (reaper::IReaperHostApplication& h)
    {
        ok = true; auto g = [&] (auto& f, const char* n) { f = reinterpret_cast<std::remove_reference_t<decltype (f)>> (h.getReaperApi (n)); if (f == nullptr) ok = false; };
        #define FCM_API(x) g (x, #x);
        FCM_API (TrackFX_AddByName) FCM_API (InsertTrackAtIndex) FCM_API (CreateTrackSend) FCM_API (RemoveTrackSend) FCM_API (GetTrackNumSends) FCM_API (GetSetTrackSendInfo) FCM_API (SetTrackSendInfo_Value) FCM_API (GetSetMediaTrackInfo_String) FCM_API (GetMediaTrackInfo_Value) FCM_API (SetMediaTrackInfo_Value) FCM_API (CountTracks) FCM_API (GetTrack) FCM_API (GetMasterTrack) FCM_API (Undo_BeginBlock2) FCM_API (Undo_EndBlock2) FCM_API (TrackFX_SetPinMappings) FCM_API (TrackFX_Show) FCM_API (TrackFX_SetEnabled) FCM_API (TrackFX_GetCount) FCM_API (TrackFX_GetFXName) FCM_API (OnPlayButton) FCM_API (OnStopButton) FCM_API (SetEditCurPos) FCM_API (GetCursorPosition) FCM_API (GetProjectLength) FCM_API (GetExtState) FCM_API (SetExtState) FCM_API (CountTrackMediaItems) FCM_API (TrackList_AdjustWindows) FCM_API (PreventUIRefresh)
        #undef FCM_API
    }
};
constexpr const char *kSection = "FiveClickMix", *kSourceMark = "P_EXT:fcm_source", *kMixMark = "P_EXT:fcm_mix";

class ReaperBridge : public DawBridge, public juce::VST3ClientExtensions
{
public:
    ~ReaperBridge() override { if (host) host->release(); }
    juce::VST3ClientExtensions* extensions() override { return this; }
    void setIHostApplication (Steinberg::FUnknown* p) override { if (p == nullptr || host != nullptr) return; void* o = nullptr; if (p->queryInterface (reaper::IReaperHostApplication::iid, &o) == Steinberg::kResultOk && o != nullptr) { host = static_cast<reaper::IReaperHostApplication*> (o); a.load (*host); } }
    bool available() override { return host != nullptr && a.ok && track() != nullptr; }
    juce::String dawName() const override { return "REAPER"; }

    std::vector<app::LiveSource> sources() override
    {
        std::vector<app::LiveSource> v; if (! available()) return v; auto* me = track(); if (me == a.GetMasterTrack (project())) return v; const int n = a.GetTrackNumSends (me, -1); bool used[app::kLivePairs + 1] {};
        for (int i = 0; i < n; ++i)
        {
            auto* s = static_cast<MediaTrack*> (a.GetSetTrackSendInfo (me, -1, i, "P_SRCTRACK", nullptr)); const int* d = static_cast<const int*> (a.GetSetTrackSendInfo (me, -1, i, "I_DSTCHAN", nullptr)); if (s == nullptr || d == nullptr || (*d & 1024) || (*d & 1)) continue; const int pair = (*d & 1023) / 2; if (pair < 1 || pair > app::kLivePairs || used[pair]) continue; used[pair] = true;
            auto nm = text (s, "P_NAME"); if (nm.isEmpty()) nm = "Track " + juce::String ((int) a.GetMediaTrackInfo_Value (s, "IP_TRACKNUMBER")); v.push_back ({ pair, text (s, "GUID").toStdString(), nm.toStdString() });
        }
        std::sort (v.begin(), v.end(), [] (auto& x, auto& y) { return x.pair < y.pair; }); return v;
    }

    juce::String connect (const juce::String& direction) override
    {
        if (! available()) return "REAPER did not give access to its tracks."; auto* pr = project(); auto* me = track(); auto* master = a.GetMasterTrack (pr); const bool onMix = me != master && text (me, kMixMark).isNotEmpty(); MediaTrack* mix = onMix ? me : nullptr; if (! mix) for (int i = 0; i < a.CountTracks (pr); ++i) if (auto* t = a.GetTrack (pr, i); text (t, kMixMark).isNotEmpty() && fxIndex (t) >= 0) mix = t;
        const auto src = candidates (pr, me, mix); if (src.empty()) return mix ? "All tracks that feed the master are already connected." : "No tracks to connect: only tracks that contain something and feed the master are used."; bool used[app::kLivePairs + 1] {}; if (mix) for (int i = 0; i < a.GetTrackNumSends (mix, -1); ++i) if (auto* d = static_cast<const int*> (a.GetSetTrackSendInfo (mix, -1, i, "I_DSTCHAN", nullptr))) if ((*d & 1023) / 2 <= app::kLivePairs) used[(*d & 1023) / 2] = true;
        a.SetExtState (kSection, "direction", direction.toRawUTF8(), false); a.Undo_BeginBlock2 (pr); a.PreventUIRefresh (1); juce::String msg;
        if (! mix)
        {
            const int at = a.CountTracks (pr); a.InsertTrackAtIndex (at, false); mix = a.GetTrack (pr, at); setText (mix, "P_NAME", "FIVE CLICK MIX"); a.SetMediaTrackInfo_Value (mix, "I_NCHAN", 64); int fx = -1; for (auto* n : { "VST3:FIVE CLICK MIX (VFX Audio)", "VST3: FIVE CLICK MIX (VFX Audio)", "FIVE CLICK MIX (VFX Audio)" }) if (fx < 0) fx = a.TrackFX_AddByName (mix, n, false, -1);
            if (fx < 0) { a.PreventUIRefresh (-1); a.Undo_EndBlock2 (pr, "FIVE CLICK MIX: connect failed", -1); return "REAPER could not load a second FIVE CLICK MIX. Rescan plug-ins, then try again. Your routing was not changed; the new empty track can be deleted."; }
            setText (mix, kMixMark, "1");
        }
        const int fx = juce::jmax (0, fxIndex (mix)); if (a.GetMediaTrackInfo_Value (mix, "I_NCHAN") < 64) a.SetMediaTrackInfo_Value (mix, "I_NCHAN", 64); for (int p = 0; p < 64; ++p) a.TrackFX_SetPinMappings (mix, fx, 0, p, p < 32 ? (int) (1u << p) : 0, p < 32 ? 0 : (int) (1u << (p - 32))); for (int p = 0; p < 2; ++p) a.TrackFX_SetPinMappings (mix, fx, 1, p, 1 << p, 0);
        int done = 0, left = 0; for (auto* s : src)
        {
            int pair = 1; while (pair <= app::kLivePairs && used[pair]) ++pair; if (pair > app::kLivePairs) { ++left; continue; } const int i = a.CreateTrackSend (s, mix); if (i < 0) { ++left; continue; } used[pair] = true; ++done;
            a.SetTrackSendInfo_Value (s, 0, i, "I_SENDMODE", 3); a.SetTrackSendInfo_Value (s, 0, i, "D_VOL", 1); a.SetTrackSendInfo_Value (s, 0, i, "D_PAN", 0); a.SetTrackSendInfo_Value (s, 0, i, "I_SRCCHAN", 0); a.SetTrackSendInfo_Value (s, 0, i, "I_DSTCHAN", pair * 2); a.SetTrackSendInfo_Value (s, 0, i, "I_MIDIFLAGS", 31); a.SetMediaTrackInfo_Value (s, "B_MAINSEND", 0); setText (s, kSourceMark, "1");
        }
        a.PreventUIRefresh (-1); a.TrackList_AdjustWindows (false); a.Undo_EndBlock2 (pr, "FIVE CLICK MIX: connect tracks", -1);
        if (! onMix) { if (const int old = fxIndex (me); old >= 0) { a.TrackFX_SetEnabled (me, old, false); a.TrackFX_Show (me, old, 2); } a.TrackFX_Show (mix, fx, 3); } // work continues in the instance on the mix track
        if (left > 0) msg = juce::String (done) + " tracks connected. " + juce::String (left) + " more did not fit: one instance mixes up to " + juce::String (app::kLivePairs) + " tracks. They still play directly to the master."; return msg;
    }
    juce::String disconnect() override
    {
        if (! available()) return {}; auto* pr = project(); auto* me = track(); a.Undo_BeginBlock2 (pr); for (int i = a.GetTrackNumSends (me, -1); --i >= 0;) if (auto* s = static_cast<MediaTrack*> (a.GetSetTrackSendInfo (me, -1, i, "P_SRCTRACK", nullptr))) if (text (s, kSourceMark).isNotEmpty()) { a.SetMediaTrackInfo_Value (s, "B_MAINSEND", 1); setText (s, kSourceMark, ""); a.RemoveTrackSend (me, -1, i); }
        a.TrackList_AdjustWindows (false); a.Undo_EndBlock2 (pr, "FIVE CLICK MIX: disconnect tracks", -1); return {};
    }
    void play() override { cursor = a.GetCursorPosition(); a.OnStopButton(); a.SetEditCurPos (0, false, false); a.OnPlayButton(); }
    void stop() override { a.OnStopButton(); if (cursor >= 0) a.SetEditCurPos (cursor, false, false); cursor = -1; }
    double songLength() override { return a.GetProjectLength (project()); }
    juce::String takeCommand() override { if (! available()) return {}; juce::String c (juce::CharPointer_UTF8 (a.GetExtState (kSection, "command"))); if (c.isEmpty()) return {}; const bool isMix = anyTrack || text (track(), kMixMark).isNotEmpty(); if (c != "connect" && ! isMix) return {}; a.SetExtState (kSection, "command", "", false); return c; }
    void publish (const juce::String& s) override { if (available() && (anyTrack || text (track(), kMixMark).isNotEmpty()) && s != last) { last = s; a.SetExtState (kSection, "status", s.toRawUTF8(), false); } }
    juce::String handoverDirection() override { if (! available() || text (track(), kMixMark).isEmpty()) return {}; juce::String d (juce::CharPointer_UTF8 (a.GetExtState (kSection, "direction"))); if (d.isNotEmpty()) a.SetExtState (kSection, "direction", "", false); return d; }
private:
    MediaTrack* track() const { return host ? static_cast<MediaTrack*> (host->getReaperParent (1)) : nullptr; } ReaProject* project() const { return static_cast<ReaProject*> (host->getReaperParent (3)); }
    juce::String text (MediaTrack* t, const char* key) const { char b[4096] {}; return a.GetSetMediaTrackInfo_String (t, key, b, false) ? juce::String (juce::CharPointer_UTF8 (b)) : juce::String(); }
    void setText (MediaTrack* t, const char* key, const char* v) const { char b[256] {}; juce::String (v).copyToUTF8 (b, sizeof b); a.GetSetMediaTrackInfo_String (t, key, b, true); }
    int fxIndex (MediaTrack* t) const { for (int i = 0; i < a.TrackFX_GetCount (t); ++i) { char b[512] {}; if (a.TrackFX_GetFXName (t, i, b, sizeof b) && juce::String (juce::CharPointer_UTF8 (b)).contains ("FIVE CLICK MIX (")) return i; } return -1; }
    /** Tracks whose sound reaches the master directly. A folder with its own effects, items or fader move stays one unit; a plain folder is opened. */
    std::vector<MediaTrack*> candidates (ReaProject* pr, MediaTrack* me, MediaTrack* mix) const
    {
        std::vector<MediaTrack*> v; const int n = a.CountTracks (pr); int depth = 0, skipBelow = -1;
        for (int i = 0; i < n; ++i)
        {
            auto* t = a.GetTrack (pr, i); const int fd = (int) a.GetMediaTrackInfo_Value (t, "I_FOLDERDEPTH"), here = depth; depth = juce::jmax (0, depth + fd); if (skipBelow >= 0 && here > skipBelow) continue; skipBelow = -1; if (t == mix || (t == me && fxIndex (t) >= 0) || text (t, kMixMark).isNotEmpty()) { if (fd == 1) skipBelow = here; continue; }
            const bool out = a.GetMediaTrackInfo_Value (t, "B_MAINSEND") > 0.5, content = a.CountTrackMediaItems (t) > 0 || a.GetTrackNumSends (t, -1) > 0 || a.GetMediaTrackInfo_Value (t, "I_RECARM") > 0.5; if (fd == 1) { const double vol = a.GetMediaTrackInfo_Value (t, "D_VOL"); if (! out || content || a.TrackFX_GetCount (t) > 0 || std::abs (vol - 1) > 0.001) { skipBelow = here; if (out) v.push_back (t); } continue; }
            if (out && content) v.push_back (t);
        }
        return v;
    }
    reaper::IReaperHostApplication* host = nullptr; Api a; double cursor = -1; const bool anyTrack = juce::SystemStats::getEnvironmentVariable ("FCM_DAW", "") == "sends"; // test only
    juce::String last;
};
}
std::unique_ptr<DawBridge> makeReaperBridge() { return std::make_unique<ReaperBridge>(); }
}
