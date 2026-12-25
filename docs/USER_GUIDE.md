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

## Export

WAV 16/24/32-bit, AIFF or FLAC, at the session rate or 44.1 to 192 kHz, optionally with bus stems. 16 and 24-bit files are dithered.

## Plug-in: FIVE CLICK MIX Strip

1. Put it on each track that should take part.
2. Play the busiest section, press **Listen** on each, press again to finish.
3. Check the instrument, press **Build strip**.
4. Press **Balance linked tracks** on any instance.

For kick/bass ducking, route the kick to the bass plug-in's sidechain in your DAW. **Low latency** gives zero latency for recording; saturation then runs without oversampling and the output limiter is off.
