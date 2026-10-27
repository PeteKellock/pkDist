# pkDist Transfer-Curve Simulator — Frozen Snapshot

## Files
- `pkDist_transfer_curve.html`: standalone simulator, including HTML, CSS, and JavaScript.
- `MATHEMATICS.md`: equations and behaviour notes.
- `README.md`: this file.

## Language / dependencies
The simulator is a single self-contained HTML file:
- HTML provides the controls and two canvas elements.
- CSS controls the layout and appearance.
- JavaScript implements the transfer function, DC-offset removal, normalization, graph drawing, reset, and randomization.
No external libraries, server, build step, or internet connection are required.

## How to run
Open `pkDist_transfer_curve.html` in a modern desktop browser (Chrome, Safari, Firefox, or Edge). The file runs locally.

## Frozen behaviour
- Two graphs: transfer curve and two-cycle sine input/output.
- Nine sliders: a2, a3, a4, a5, sinusoid depth D, frequency F, phase, clipping amount C, and threshold R.
- Clipping blend amount uses `c = sqrt(C)`.
- Remove DC offset averages 10,001 samples of the two-cycle sine-driven output and subtracts that mean.
- Normalize and Remove DC offset checkboxes are independent and are not changed by Reset or Randomize.
- Reset sliders sets all nine sliders to zero.
- Randomize sliders chooses values on each slider's existing step grid.
- The plotted vertical range is fixed at -1.5 to +1.5.

## Preservation note
This is a standalone reconstruction of the latest simulator source included in the conversation, packaged so it can be saved and run independently. Keep an untouched backup of this folder before making future changes.
