# Analysis and automatic mixing

This is measurement and rule-based engineering, not a trained neural network. Nothing is random and every decision is listed under **Insight** with the numbers behind it.

**Measured per track.** BS.1770 loudness (overall and while playing), peak and true peak, crest, level range, noise floor, 40-band ERB spectrum, resonances, sibilance, onsets, attack, decay, pitch and pitch movement, harmonicity, flatness, stereo width and correlation, and a 100 ms x 40-band energy map.

**Instrument recognition.** File-name vocabulary first. If the name says nothing, a Gaussian classifier scores eleven acoustic features against 14 instrument models. Model values were set by hand from measurements of real one-shots, loops, speech and one song's stems.

Measured on those same recordings with names removed (so this is a calibration score, not an independent test):

| Material | Correct group | Exact instrument |
|---|---|---|
| 247 patterns built mostly from raw one-shots, many of them electronic | 72 % | 60 % |
| 11-track synthetic song (test suite) | 10 of 11 | 8 of 11 |

Kick against synthetic bass one-shots is the weakest pair. Room mics, strings, FX and backing vocals are only recognised by name. A wrong guess is corrected in the instrument menu of the track.

**Masking.** Each part's energy is spread to neighbouring bands (-8 dB per band upwards, -25 dB downwards). A band of the target counts as heard to the degree it stands above the sum of everything else, weighted by loudness. The displayed "after" value does not include ducking, so it is slightly pessimistic.

**Build.** Trim to a common working level, high-pass from the lowest musical energy, half-way EQ towards the instrument's goal, dynamic cuts on resonances, gate only if bleed is present, de-esser only if sibilance is measured. Compressor thresholds are solved by processing the real audio and correcting up to four times.

**Mix.** Measures loudness after each real strip, sets faders to role levels for the chosen direction and priority, pans, checks polarity of multi-mic kick and snare, separates kick and bass by ducking and EQ, makes the guitar/keys buses step back for the lead vocal, then raises important parts that are still hidden (up to 2.5 dB). Bus compression is solved on a render of the busiest section.

**Finalize.** Renders the whole song, moves the mix half-way (at most 3 dB) towards the direction's average spectrum, sets glue compression, then runs the real limiter over the whole song until the loudness target is met. It stops if the target would cost more than 6 dB in the limiter.
