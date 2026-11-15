pkDist User Manual — rebuild notes

Review output: User Manual Draft 0.01.pdf
Editable manuscript: User Manual Draft 0.01.md
Vector builder (figures, plot, layout, links): build_manual.swift
Supplied vector signal-flow figures: pkDist-Signal-Flow-Figures.pdf

The manuscript and source references are pinned to Git commit b9e6905
(full hash b9e6905372fa80ca7f6a307ec8a1b1f940f1832d), VST3 build identifier
2026-11-14 22:28:16. The orientation screenshot is read from
../_Test Results/Screenshot 2026-11-14 at 17.37.58.png and is visibly from an
earlier build; replace that source with a matching capture before publication.

From the pkDist repository root, run:

    swift '_User Manual/build_manual.swift'

The script uses macOS Swift, AppKit, CoreText, CoreGraphics, and PDFKit. It
embeds the supplied flow PDF pages as native PDF drawing operations, draws the
Sinusoid comparison and control/state flow as vectors, and writes the review
PDF in this folder. It also renders temporary page previews under the system
temporary directory for visual inspection. No plug-in build is performed.

After a pkDist source change, verify all line references against the intended
commit, review all parameter values and diagram routing, update the editorial
notes for outstanding Max/Ableton checks, then rebuild and inspect every page.
