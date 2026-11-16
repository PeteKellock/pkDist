# pkDist pilot presets

All three presets keep Oversampling 4x, Remove DC, Normalize Final TC, and Normalize Multiple TC Stages on, with RMS Level Compensation off. Each uses one to three active stages. The proposed descriptions below are design intent informed by the offline measurements; they are not claims of having been heard in Max.

## Soft Brass — gentle

A lightly asymmetric polynomial tilt adds restrained even-harmonic body while preserving the note. Try it first on a 440 Hz sine at 0.12 peak, then on a clean vocal or picked guitar.

## Tidal Glass — moderate

A fifth-order polynomial feeds a depth-scaled sinusoid for a more obvious glassy edge, with mild Level Independence helping the curve react more consistently across input levels. Try the level-matched 240/360 Hz fifth first.

## Broken Lattice — extreme

A saved six-segment Linear contour drives clipping before a steep low-pass stage; 0.55 Dry/Wet keeps its strong new tones and filtered saw character while reducing the full-wet output jump. Try the 240/360 Hz fifth or the band-limited saw.

## Max audition check

1. Load the Release ARM64 VST3 in a fresh Max `mcs.vst~` instance. Feed a sine or the supplied `Fifth`/`Saw` dry WAV.
2. Load each pilot from `_Presets/` in turn. Keep host input gain and all plug-in settings fixed; RMS Level Compensation is off. Broken Lattice deliberately uses 0.55 Dry/Wet; the other two are fully wet.
3. Compare at the same playback level first. Then use the level-matched WAV set for tone-only comparison and the raw WAV set to hear the actual output level.
4. Listen for stability across quiet/loud inputs and for changes through attack, sustain, and release. Record whether the measured descriptions sound accurate and whether the interval tones remain clear.
