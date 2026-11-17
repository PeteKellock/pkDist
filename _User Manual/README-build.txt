pkDist User Manual — Draft 0.1 rebuild

Current review PDF: User Manual Draft 0.1.pdf
Editable manuscript: User Manual Draft 0.1.md
Vector/layout builder: build_manual_0_1.swift
Supplied signal-flow figures: pkDist-Signal-Flow-Figures.pdf
Separate host/publication checklist: Review checklist Draft 0.1.md

Draft 0.1 is pinned to Git commit 78a483caf08410df241c718678fd7463de459ab9 and the matching Release ARM64 VST3 build identifier 2026-11-16 18:12:58. Draft 0.01 and build_manual.swift are preserved unchanged for comparison.

From the pkDist project root, run:

    swift '_User Manual/build_manual_0_1.swift'

The builder uses Swift, AppKit, CoreText, CoreGraphics, and PDFKit. It inserts Figures 1a/1b as vector PDF pages, draws the control/state flow and sinusoid comparison plots as vectors, adds PDF links for the contents and cross-references, and renders page previews/contact sheets under the system temporary directory for inspection. It does not build the plug-in.
