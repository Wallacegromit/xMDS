# Artwork Editor

The is a major add-on on the xMDS application. The goal is to be able to draw automaticaly the associated artwork to a microstrip design. The associated design needs to include all necessary description like : bend, tee, curves, steps, etc ...

This artwork will require also some manupulation tool to adjust the produced artwork. This tools can look like some kind of AUTOCAD function. There used to exist a tool (under DOS) named TS2ACAD.EXE to provide a DXF file creation from a touchstone description.

The first version is the creation of this export only.
## Status

Version 2.0 implements this first step: the artwork is drawn from the
circuit page and exported as a DXF file (AutoCAD R12, layers METAL, VIA,
BRIDGE, PARTS, PORTS, TEXT, BOARD).

* GUI: Menu > Layout (or WINDOW > Artwork) opens the ARTWORK window
  (preview, report, DXF export); also File / TOOLS > Export Artwork (DXF).
* Command line: `xmds -dxf design.dsn out.dxf [mm|um|mil|inch] [-nonames]`.
* Elements drawn: MLIN, MLOC, MLSC, TLIN/TLOC/TLSC (made into microstrip),
  MCLIN, MSTEP, MGAP, BEND, MBEND, MCURVE, MEANDER, MTAPER, MICAP, MTEE,
  MRSTUB, SPIRAL (with air bridge), SUB blocks (recursively), footprints
  for R/C/L (SMD0402/0603) and other parts, vias at grounded pins.
* Code: `src/artwork.c`; user documentation: manual chapter "Artwork and
  DXF export", lesson 3 section "From the circuit to the artwork",
  `doc/xMDS_manual.md` section 6a.

Next steps (manipulation tools, AutoCAD-like): select and move parts of
the artwork, stretch a line, mirror / rotate, measure, add free shapes,
keep the edits with the design.
