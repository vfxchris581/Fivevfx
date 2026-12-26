# Architecture

```
source/dsp        processors, framework-free C++17, 64-bit internal
source/engine     session model, real-time mix graph, offline renderer
source/analysis   FFT, track measurements, instrument recognition, tempo, polarity
source/mixing     masking model, strip builder, automatic mixer
source/shared     file import/export, session files (JUCE)
source/ui         theme, strip editor (used by app and plug-in)
source/app        application
source/plugin     VST3/AU strip, inter-instance link
tests             measured tests, headless app check, plug-in check
```

The first four folders do not depend on JUCE. App, plug-in and tests link the same library, so they run the same code.

**Parameters.** Each processor is described by a `ParamLayout` and controlled through a `ParamSet` of atomics. Saving, undo, automation, the editor and the automatic mixer all use these values.

**Signal path.** Tracks > group buses > master strip > true-peak limiter. Sends feed a reverb and a delay whose returns pass one strip and join at the master. All strips have the same constant latency, so every path is sample-aligned by construction.

**Strip order.** Trim/polarity, HP/LP, gate, six-band static/dynamic EQ, keyed ducker, compressor, three-band compressor, de-esser, transient designer, exciter, saturation, clipper, imager, output.

**Real-time rules.** No locks, allocation or file access on the audio thread. New graphs are swapped in through an atomic pointer and freed on the message thread. Helper threads claim track jobs from an atomic ticket; the audio thread never waits for a sleeping helper. Long files are memory-mapped and read ahead of the playhead.

**Precision.** Files are held as 32-bit float; processing is 64-bit.

**Key sources.** A track or bus used as a ducker key cannot itself be keyed. This prevents cycles.

**Plug-in link.** Instances share a memory-mapped file with one sequence-locked slot each, touched only by the message thread. It also works when a host runs plug-ins in separate processes. Audio does not travel through it: sample-accurate ducking uses the host's sidechain.

## Third-party plug-ins

`engine/Insert.h` is the framework-free interface; `host/PluginHost` implements it with JUCE's VST3 host. Slots run after the strip and before the fader. Tracks, buses/returns and master are three stages; each stage waits for its slowest member, so paths stay sample-aligned. Ducker keys are tapped before the slots. Every plug-in has an offline twin with the same settings, used by renders and measurements, so the audible one is never disturbed.

`host::readControls` recognises knobs from parameter names and displayed values. `mixing/Dialer` sets them on the twin: an EQ is fitted until its impulse response matches the planned curve; a compressor's threshold is searched until the measured reduction matches the plan, with a quiet probe tone separating fixed gain from compression. Results outside tolerance are rejected and the built-in tool is used. The accepted settings are then copied to the audible plug-in.

## FIVE CLICK MIX Send

`plugin/Hub` is a block of memory shared by all binaries in the DAW's process (its address travels in a process environment variable). Each Send writes its track into a lock-free ring tagged with song positions; `SendBridge` reads them on the main output. DAWs differ in how they delay-compensate and report positions, so each lane's delay is measured: on playback the Sends, one after another, output a 1023-sample coded burst, and the full plug-in finds it in its input by correlation (its own input is muted meanwhile). REAPER uses its routing API instead (`Bridges.cpp`).
