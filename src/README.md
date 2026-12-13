# xMDS — an HP 85150B MDS remake (X11 / Motif / ngspice)

xMDS recreates the look and workflow of the HP 85150B *Microwave Design
System* (HP EEsof, HP‑UX workstations, late 1980s/early 1990s): the verb
command bar, the **Menu** and **Components** panels, a purple desktop with
floating CIRCUIT PAGE and DISPLAY windows, rectangular / Smith / polar plots.

It is written in C using **only Xlib, Xt and Motif**. Circuit simulation is
delegated to **ngspice**, run in batch mode.

## Build

Requirements: a C compiler, Motif 2.x development files (`libmotif-dev`),
X11/Xt headers, and an `ngspice` executable (tested with ngspice‑44).
Optimization (PERFORM > Optimize, F6) also needs the `asco` optimizer
(tested with ASCO 0.4.11). See ../INSTALL for a step-by-step installation.

```sh
cd src
make            # produces ./xmds
make install    # optional, PREFIX=/usr/local/bin (default ../bin)
```

## Run

```sh
./xmds                         # empty design
./xmds ../test/sample/bjt_amp.dsn     # open a design
./xmds -netlist design.dsn     # print the ngspice netlist (no X needed)
./xmds -dump data.s2p          # print a parsed Touchstone file
./xmds -touchstone design.dsn out.s2p DB   # simulate, export S-parameters
./xmds -monte design.dsn       # Monte Carlo analysis, report on stdout
./xmds -sweep design.dsn       # parameter sweep, report on stdout
XMDS_NGSPICE=/opt/ngspice/bin/ngspice ./xmds    # choose the simulator
XMDS_ASCO=/usr/local/bin/asco ./xmds            # choose the optimizer
XMDS_DEBUG=1 ./xmds design.dsn      # debug mode: keep the intermediate files
XMDS_CORES=4 ./xmds design.dsn      # 4 ngspice runs in parallel (MC, sweep)
XMDS_THREADS=4 ./xmds design.dsn    # 4 OpenMP threads per ngspice run
```

Design files (`*.dsn`) in the current directory show up as disk icons on
the desktop; double‑click one to open it.

## Source map

| file        | contents                                                     |
|-------------|--------------------------------------------------------------|
| `main.c`    | application shell, command bar, Menu/Components panels, desktop, file ops |
| `mdi.c`     | MDS‑style internal windows (move, resize, iconify, maximize)  |
| `schem.c`   | CIRCUIT PAGE editor: placement, wires, selection, drag, undo hooks |
| `plot.c`    | DISPLAY windows: rectangular, Smith, polar, table, markers (Min, Max, 3 dB bandwidth, select and drag), the SWR circle of a Smith chart, zoom, CSV, goal barriers, Monte Carlo runs |
| `dialogs.c` | parameter editor (fields, the *Model* radio buttons of a part, *Browse...* for a data or model file), trace/axes dialogs, microstrip calculator, text windows |
| `complib.c` | component library (symbols, parameters, netlist templates, the model choice of a part: internal, S2P file, SPICE file) |
| `symbol.c`  | renderer for the symbol vector language                      |
| `design.c`  | design database, `.dsn` file format, snapshot undo/redo, the model in use of a part (`Type`) and the parameters it shows |
| `netlist.c` | connectivity extraction and ngspice deck writer (incl. S1P/S2P blocks and the parts whose model is a Touchstone file, Q losses, discontinuities incl. gap, curve, meander, taper, interdigital capacitor, radial stub, spiral, coupled lines, packages) |
| `sim.c`     | asynchronous ngspice batch run, synchronous run for optimizer trials, ASCII raw‑file reader |
| `expr.c`    | complex vector expression evaluator for traces               |
| `units.c`   | engineering‑value parser, formatting, microstrip line, discontinuity (step, bends, tee, gap, open end), coupled lines, spiral inductor and pad formulas |
| `touchstone.c` | Touchstone (.sNp) reader (Y/Z→S, per-port reference renormalisation) and writer (MA/DB/RI, v1.1 or v2.0), imported datasets, data file lookup, `-touchstone` export |
| `spicelib.c` | scanner for SPICE model files (.model / .subckt / .lib sections) used by devices |
| `vfit.c`    | vector fitting of Touchstone data (common poles, relaxed/fast QR form, eigenvalues by Hessenberg QR), passivity check and residue perturbation, for the time-domain S1P/S2P model written by `netlist.c` |
| `optim.c`   | optimization: OPTIM/GOAL setup, goal cost, `xmds -opteval` (one trial), ASCO run in `<tmpdir>/opt` with progress, result dialog and write-back |
| `results.c` | results kept next to the design: `name.res` written after each simulation / Monte Carlo run and on Save As, read on opening, netlist fingerprint (FNV-1a) to tell stale results |
| `monte.c`   | Monte Carlo: MONTE setup, random draws (xorshift, Gaussian / uniform), parallel ngspice jobs in `<tmpdir>/mcJ`, runs attached to the nominal datasets, yield and report, `xmds -monte`; parameter sweep (PSWEEP: lin / log / list values, report per value, `xmds -sweep`) on the same jobs |
| `artwork.c` | artwork: a cell (copper polygons + ports: position, direction, width) per physical element, chained through the nets from PORT 1 (rotation from the connections, hand from the symbol), SUB blocks laid out recursively, footprints and vias, loop / width / junction checks, AutoCAD R12 DXF writer, ARTWORK window, `xmds -dxf` |
| `hier.c`    | hierarchy: SUB definitions built from the ports of a sub-design, value expression evaluator and variable scope, push/pop navigation (the `.subckt` generation is in `netlist.c`) |

See `../doc/xMDS_manual.pdf` for the user's manual with a step-by-step
tutorial (LaTeX source in `../doc/manual/`, rebuild with `make` there:
pdflatex + pstricks via auto-pst-pdf), `../doc/xMDS_manual.md` for a short
text version, and `../test/sample/` for example designs.
