# User guide

## The five steps

1. **Import.** Drop a folder of WAV, AIFF or FLAC tracks. The session takes the most common sample rate of the files.
2. **Analyze.** Check the instrument menu on each track; a wrong one is worth fixing now.
3. **Build.** Creates the channel strips.
4. **Mix.** Balance, panning, ducking, sends and buses.
5. **Finalize.** Tone and loudness of the whole song.

Pick the musical direction before Build. **Run all steps** does 2 to 5 in one go. Pressing a later step runs any missing earlier ones. Pressing a step again redoes it and replaces manual changes made to those settings, except on tracks marked **K** (keep). Every step is one Undo. Cancel leaves the mix as it was.

## Mixer

- **M S Ø K**: mute, solo, polarity, keep.
- **Priority 1 to 5**: how important a part is. Applies the next time you press Mix.
- Blue knobs: reverb and delay sends. Right-click a track to move, re-route or remove it.
- Double-click a control to reset it, or a name to rename it.
- Space: play. Ctrl/Cmd+Z, Shift+Z: undo, redo. Ctrl/Cmd+S: save. M and S act on the selected channel.
- Tracks view: click to move the playhead, drag on the ruler to loop.

## Mix with your own plug-ins

**EQ and compressor on every track.** Next to *Run all steps* are two buttons, *EQ: Built-in* and *Comp: Built-in*. Click one and choose a VST3 plug-in. FIVE CLICK MIX tries it at once and tells you whether it can set its knobs. Then run Build, Mix and Finalize: your plug-in is loaded on every track, set, and measured, and the matching built-in tool is switched off. The compressor is also used on the drum, vocal and guitar buses, and both on the master. *Insight* lists every setting. Where a plug-in cannot be set, the built-in tool does that job. Lock a track (K) to keep it unchanged.

**Single plug-ins.** The *YOUR PLUGINS* row shows six slots for the selected channel, after the built-in strip and before the fader. Click *+ Add plugin*, choose one, and say what it does: add to the built-in tools, or replace one of them. Click a slot to open the plug-in, the dot to switch it on or off, the arrow for more (job, who sets its knobs, move, copy to every track, replace, remove). After changing a plug-in by hand, run Mix and Finalize again to rebalance the levels.

Your plug-in takes the place of the built-in EQ or compressor panel and shows what was set. While it is not set yet, or cannot be, a notice says that the built-in tool is still working and why; *Use mine, I'll set it* hands the job to your plug-in with your own settings. With several EQs on a channel the first cuts and the next boosts; several compressors share the compression.

**Plug-ins that hide their knobs (Helix and similar).** Add your EQ or compressor block, right-click each of its knobs and choose *Automation*. Set the slot's job to EQ or compressor and press Build. To use the same setup everywhere, choose *Copy to every track* in the slot's menu before pressing Build. Not tested with Helix itself.

Build sets the plug-ins again from scratch. To keep your own knob settings, choose *I set its knobs* in the slot's menu or lock the track.

## Export

WAV 16/24/32-bit, AIFF or FLAC, at the session rate or 44.1 to 192 kHz, optionally with bus stems. 16 and 24-bit files are dithered.

## Plug-in: FIVE CLICK MIX (the whole application)

### REAPER: mix the tracks in your project

1. Save your project. Insert **FIVE CLICK MIX** on the master track.
2. Pick a musical direction and press **Connect my REAPER tracks**. A new track named FIVE CLICK MIX appears and its window opens. Your tracks are routed into it after their own effects.
3. Press **Run all steps**. The song plays once from the start while the plug-in listens, then it builds the mix. Stop playback to finish listening early.
4. Press play in REAPER. You hear your live tracks mixed; change an amp or record a new take and the mix follows.

- Connected tracks: everything that contains items (or is armed, or receives audio) and feeds the master. A folder with its own effects or fader move is connected as one track; a plain folder is opened.
- Up to 31 tracks per instance.
- The REAPER faders and pans of connected tracks are bypassed, not changed. Mix in the FIVE CLICK MIX window. Mute and solo in REAPER still work.
- **File > Connect new REAPER tracks** adds tracks made later. **File > Disconnect and restore the routing** puts everything back; REAPER's undo works too. Disconnect before removing the plug-in, otherwise the tracks have no way to the master.
- Bypass the plug-in to compare with the unmixed tracks.
- After a big change in the parts or sounds, press **Analyze** again.
- Scripts can drive it: `reaper.SetExtState("FiveClickMix", "command", "connect", false)`, also `run`, `analyze`, `build`, `mix`, `finalize`, `disconnect`. Progress is in the `status` key.

### Studio One, Fender Studio Pro and other DAWs: mix the tracks in your song

1. Put **FIVE CLICK MIX** on the main output, as the first effect.
2. Put **FIVE CLICK MIX Send** on every track you want to mix, as the *last* effect. Add it once, then drag it from that channel onto the others. The tracks appear in FIVE CLICK MIX by themselves. Send tracks, not the buses they feed.
3. Choose a direction and press *Run all steps*, then start playback from the beginning. Stop at the end (or earlier); the mix is then built.

Once connected, a track is mixed in FIVE CLICK MIX and its Send outputs silence. Leave channel faders up and tracks unmuted: their level no longer matters, but at the start of playback each Send puts a very short test signal on its track so that FIVE CLICK MIX can measure the DAW's delays. A muted track cannot be measured, and FIVE CLICK MIX tells you so. Effects and sends *after* the Send get no sound. Up to 31 tracks.

*File > Disconnect* or removing or switching off FIVE CLICK MIX returns the tracks to normal playback.

| Version | What works |
|---|---|
| Studio One Professional / Pro, Fender Studio Pro 8 (64-bit) | VST3, and Audio Unit on Mac |
| Studio One Artist 5 and newer | VST3 |
| Studio One Artist 4 and older | Only with PreSonus' VST/AU add-on |
| Studio One Prime | No third-party plug-ins: use the FIVE CLICK MIX application with exported tracks |
| 32-bit versions | Not possible |

If tracks fall silent in Studio One 5.4 or newer, switch off *Plug-in Nap* in the Performance Monitor.

### Any DAW: mix exported files

1. Insert **FIVE CLICK MIX** on an empty audio or aux track.
2. Export your tracks as separate files (all starting at the same point) and drop the folder into the plug-in.
3. Run the five steps. The mix follows the DAW's transport, jumps and loops.

- Mute the original tracks, or you will hear both. Audio already on the plug-in's track passes through.
- If the song does not start at 0:00, put the DAW playhead where it starts and choose **File > Song starts at the DAW playhead**.
- **Play** auditions the mix while the DAW is stopped.
- The mix is saved in the DAW project. The audio files are referenced, not copied: keep them where they are.
- Files are converted to the project's sample rate.
- The DAW can automate Bypass and Mix Output. Individual faders cannot be automated yet.

## Plug-in: FIVE CLICK MIX Strip

1. Put it on each track that should take part.
2. Play the busiest section, press **Listen** on each, press again to finish.
3. Check the instrument, press **Build strip**.
4. Press **Balance linked tracks** on any instance.

For kick/bass ducking, route the kick to the bass plug-in's sidechain in your DAW. **Low latency** gives zero latency for recording; saturation then runs without oversampling and the output limiter is off.
