# xMDS User Manual

xMDS is a remake of the HP 85150B Microwave Design System user interface
built with X11/Motif, using ngspice/asco as its simulator.

![screeshot](./screenshot.png)

Some extra tools are also in the final (3.0) version given on request
* xsmith : a smith chart calculator Motif based
* xmom : a MoM on the layout integrated in smds and command line over GDS file
* full example uw and ic (180nm)
  

Version 2.3. The full manual with a step‑by‑step tutorial is
`xMDS_manual.pdf` (LaTeX source in `manual/`); this file is a short
text version.

**New in 2.3**

* deactivate a component as in ADS: `x` leaves it out of the simulation
  (pins open), `Shift+X` deactivates and shorts it (its pins one node);
  it stays on the page and in the artwork – section 4
* LPAR and RPAR, a parasitic inductor and resistor drawn in grey:
  simulated, but not in the artwork

**New in 2.2**

* parameter sweep: a PSWEEP controller simulates the design for the
  values of one variable, or of two (every pair), with F8; the runs are
  coloured by value (shaded by the second variable) and a report gives
  the goals for each run; `xmds -sweep design.dsn` – section 4c
* CPAR, a parasitic capacitor drawn in grey: simulated, but not in the
  artwork

**New in 2.1**

* trace functions for amplifier design: Rollett factor `rollett()`,
  maximum gain `gmax()`, stability circles `stabin(f)` / `stabout(f)`
  and constant gain circles `gainin(G,f)` / `gainout(G,f)` on the Smith
  chart
* noise: the noise block of `.s2p` files is read (`nfmin`, `gopt`,
  `rn`); `nf()` and the noise figure circles `nfcirc(NF,f)`
* a simulation controller can be disabled without removing it (key `x`;
  in 2.3 any component)
* SET > Show Node Names writes the netlist name of every net on the page

**New in 2.0**

* artwork: the layout of the microstrip circuit is drawn from the
  circuit page (lines, steps, tees, bends, curves, meanders, tapers,
  coupled lines, gaps, radial stubs, spirals, interdigital capacitors,
  footprints of the lumped parts, vias), shown in the ARTWORK window
  (Menu > Layout) and written as a DXF file – section 6a
* `xmds -dxf design.dsn out.dxf [mm|um|mil|inch]` writes it without X

**New in 1.5**

* Monte Carlo analysis: a MONTE controller draws VAR variables within
  their tolerances, every draw is simulated, the runs are overlaid on
  the displays and the yield against the GOALs is reported; F7 –
  section 4b
* kept results: the last simulation or Monte Carlo analysis is saved
  next to the design (`name.res`) and shown again on opening, with a
  warning when the circuit has changed since – section 4
* optimization goals drawn as barriers on the plots of their
  expressions – section 4a
* installation and compilation – section 0; numbers are always read and
  written with a decimal point, whatever the locale (symbols were not
  drawn with LANG=fr_FR)

**New in 1.4**

* optimization: an OPTIM controller varies VAR variables within their
  ranges until the GOALs on trace expressions are met; the search is
  done by ASCO (differential evolution) running ngspice; F6 – section 4a
* Touchstone export: TOOLS (or File) > Export Touchstone (.sNp) writes
  the S‑parameters of a simulation or of imported data, MA/DB/RI, any
  number of ports; `xmds -touchstone` does it from the command line –
  section 6
* microstrip MCURVE (curved line), MEANDER (meander line), MTAPER
  (linear or exponential taper) and MICAP (interdigital capacitor) –
  section 3
* S1P / S2P blocks in transient and DC analyses: a rational model fitted
  to the data by vector fitting (made passive when the data are) –
  section 6

**New in 1.3**

* hierarchical design: a design placed in another one as a SUB block;
  its ports are the pins, its VAR variables the parameters (`Params`
  per instance); `h` pushes into the selected block, `u` goes back up –
  section 3a
* values may be expressions of variables (`W`, `2*L`, `sqrt(Z1*Z2)`) in
  every part, microstrip included – section 2

**New in 1.2**

* SPIRAL planar spiral inductor (square, hex, oct, circular) with
  ground‑plane correction, copper loss and capacitance to ground – section 3
* MRSTUB microstrip radial stub, valid in every analysis – section 3
* MCLIN symmetric coupled microstrip lines (W, S, L), even/odd modes
  after Kirschning–Jansen, for couplers and filters – section 3
* MGAP microstrip series gap (W1, W2, S), Kirschning–Jansen–Koster,
  for gap‑coupled resonators and filters – section 3
* LCOUP coupled inductors (L1, L2, coupling factor K) and XFMR ideal
  transformer (turns ratio r) in the Lumped group – section 3
* packages: `Pkg` = SMD0402 / SMD0603 on R, C, L and SOT23 / SOT323 on
  diodes and transistors (pads, series/lead L, parasitic C) – section 3

**New in 1.1**

* quality factor `Q` (with `F`, `Mode`) on C and L – section 3
* microstrip discontinuities MSTEP, BEND, MBEND, MTEE – section 3
* Touchstone files as circuit components, S1P / S2P – section 6
* device models from SPICE files (`File`, `Model`, `.lib` sections) on
  DIODE, NPN, PNP, NMOS, PMOS, MESFET – section 3
* *Browse...* button for file parameters, with a list of the models
  that fit the device
* netlist warnings (unconnected pins, sweeps outside Touchstone data)
  are shown in the status line when the simulation finishes

## 0. Installation

xMDS is one executable, `xmds`; symbols, help and netlist rules are
compiled in. It needs an X11 display with Motif, **ngspice** (tested
with 44) and, for optimization only, **ASCO** (tested with 0.4.11).
The file `INSTALL` at the top of the source tree has the same steps.

1. Packages – Debian/Ubuntu:
   `sudo apt install build-essential libmotif-dev libxt-dev libx11-dev xfonts-base ngspice`;
   Red Hat/Rocky/Alma:
   `sudo dnf install gcc make motif-devel libXt-devel libX11-devel xorg-x11-fonts-misc`
   (ngspice from EPEL or source). The misc‑fixed fonts must be on the X
   server, i.e. the machine that shows the windows (`ssh -X`, Windows X
   servers).
2. ngspice – check `ngspice -v`; if older than 44 and a sample fails,
   build ngspice‑44 from source
   (`./configure --with-x=no --enable-xspice --disable-debug && make && sudo make install`).
3. ASCO (optional) – build 0.4.11 from source and put `asco` on the PATH.
4. Build – `cd xMDS/src; make; sudo make install PREFIX=/usr/local/bin`
   (PREFIX is the directory of the executable, default `../bin`; it gets
   `xmds-2.3` and the link `xmds` to it, a previous `xmds-2.3` is kept as
   `xmds-2.3.old`).
5. Check – in `test/sample`: `xmds -netlist rc_lowpass.dsn`, then
   `xmds -touchstone lpf_microstrip.dsn /tmp/lpf.s2p DB`, then start
   `xmds`, open `rc_lowpass` and press F5.
6. Configure – `XMDS_NGSPICE`, `XMDS_ASCO` (section 9); the SET menu
   paths are not saved.

Problems:

* no symbols or wires, empty part buttons, axis labels "0,5" – a locale
  with a decimal comma (fr_FR, de_DE…) and a build older than 1.5;
  rebuild, or run `LC_NUMERIC=C xmds`;
* `Xm/Xm.h: No such file` – Motif development package missing;
* `libXm.so.4` not found at start – Motif run‑time missing on that
  machine;
* labels in another font – misc‑fixed fonts missing on the X server.

## 1. The screen

```
+---------------------------------------------------------------------+
| WINDOW PERFORM SET SELECT INSERT MOVE COPY DELETE UNDO TOOLS HELP   |  command bar
+-----------+---------------------------------------------------------+
| Menu      |  desktop (purple)                              [disk]   |
|  Design   |   +-- [rw] name: CIRCUIT PAGE 1 ------------+  [disk]   |
|  Layout   |   |SL| schematic                            |           |
|  Present. |   |WI|                                      |           |
|  Document |   +--------------------------------------- -+           |
|  Workbench|   +-- [rw] name: DISPLAY 1 --+                          |
|  File     |   | TRACES AXES AUTO ...     |                          |
| Components|   | plot                     |                          |
|  [group]  |   +--------------------------+                          |
|  ** Done**|                                                         |
|  palette  |                                                         |
+-----------+---------------------------------------------------------+
| prompt / status line                                   x: 12 y: -3 |
+---------------------------------------------------------------------+
```

* **Command bar** – MDS style verbs. MOVE, COPY and DELETE act on the
  current selection; with nothing selected they ask you to pick an object.
* **Menu** – Design (circuit page), Layout (artwork, section 6a), Presentation
  (new display), Document (netlist), Workbench (microstrip calculator),
  File (New / Open / Save / Save As / Export Netlist / Export Artwork (DXF) / Import Touchstone /
  Export Touchstone /
  Remove Data File / Quit).
* **Components** – choose a group (Lumped, Sources, Devices, T‑Lines,
  Data, Simulation, Misc) and click an icon to insert it. *More parts..* lists
  every component; *** Done *** ends the insert command.
* **Desktop** – internal windows: drag the title bar to move, drag the
  window border to resize, `_` iconifies to the bottom of the desktop,
  `O` maximizes, `X` closes. Disk icons are the `.dsn` files of the
  current directory (double‑click to open), sorted by name in as many
  columns as needed up to half of the desktop width; beyond that a
  "+N more" icon opens the file dialog.
* **Status line** – prompts, messages and cursor coordinates.

## 2. Editing the circuit page

| action | mouse / key |
|---|---|
| select, drag‑move (connected wires follow) | left button |
| add/remove from selection | Shift + left |
| box select | left drag on empty space |
| edit parameters | double‑click, `e`, or right button on a part |
| cancel current command | right button or `Esc` |
| pan / zoom | middle drag, wheel, arrows, `+` `-`, `f` = fit |
| wire mode | `w` or **WI**; click points, `space` flips the corner, double‑click / right button ends; a wire ending on a pin or wire finishes automatically |
| rotate / mirror | `r` / `m` (also while inserting) |
| copy / move selection to cursor | `c` / `v`, click to drop, `Esc` cancels |
| delete | `Del` |
| deactivate / activate a component or controller | `x` (selection, or click it) |
| deactivate and short a component | `Shift+X` |
| quick insert | `g` ground, `p` port, `n` net name, `t` text, `i` part list |
| push into the selected SUB / up to the parent | `h` / `u` (also WINDOW menu) |
| undo / redo | `Ctrl+Z` / `Ctrl+Y` (100 levels) |
| save / open / new | `Ctrl+S` / `Ctrl+O` / `Ctrl+N` |
| simulate | `F5` or **SM** |

The two‑letter strip on the page (SL, WI, RO, MI, ED, MV, CP, DL, UN, RE,
ZI, ZO, ZF, RD, GR, NL, SM) offers the same commands; hovering a button
shows its meaning in the status line.

Connectivity rules: pins and wire end points that coincide are connected;
a wire end (or pin) lying on another wire makes a T‑junction (drawn with a
dot); wires that merely cross are **not** connected. Net names (NAME part)
connect all nets with the same name; the names `0` and `gnd` mean ground.
Unconnected pins are marked with a small red square.

### Values

Values accept engineering suffixes `f p n u m k M G T` and `meg`;
**`M` means mega** (MDS convention, unlike SPICE) and `m` milli. Units are
ignored: `1.5pF`, `2.4GHz`, `50 Ohm`. Lengths are in meters and accept
`mm`, `um`, `cm`, `mil` (`0.6mm`, `20mil`). A value can also be an
expression of the variables of VAR blocks (and of the parameters of a
sub-design): `W`, `{2*L}`, `Lq*1.02`, `sqrt(Z1*Z2)`; operators
`+ - * / ^ **`, functions sqrt exp log log10 sin cos tan atan asin acos
sinh cosh tanh abs floor ceil pow atan2 min max, constant `pi`. xMDS
evaluates it itself, so microstrip and the other computed parts accept
variables too; an expression it cannot evaluate goes to ngspice
unchanged.

## 3. Components

| group | parts |
|---|---|
| Lumped | R, C, CPAR (parasitic capacitor), L, LPAR (parasitic inductor), RPAR (parasitic resistor), LCOUP (coupled inductors), XFMR (ideal transformer), GND, PORT, NAME |
| Sources | VDC, IDC, VAC, IAC, VSIN, VPULSE, VPWL, VCVS, VCCS |
| Devices | DIODE, NPN, PNP, NMOS, PMOS (level 1), MESFET (Statz) |
| T‑Lines | TLIN, TLOC, TLSC (ideal), MSUB, MLIN, MLOC, MLSC (microstrip), MCLIN (coupled lines), MSTEP, MGAP, BEND, MBEND, MTEE (discontinuities), MCURVE, MEANDER, MTAPER, MICAP, MRSTUB (radial stub), SPIRAL (spiral inductor) |
| Data | S1P, S2P (Touchstone files as components) |
| Simulation | OP, DCSWEEP, AC, TRAN, SP, OPTIONS, OPTIM (optimizer), GOAL (optimization goal) |
| Misc | VAR (.param), SUB (sub-design), SPICE (raw lines), TEXT |

* **PORT** – single‑pin port referenced to ground, with number `Num` and
  reference impedance `Z`. It is the S‑parameter port and also an AC
  source (`Vac=auto` drives port 1 with 1 V and the others with 0).
  Ports must be numbered 1..N.
* **Parasitic inductor (LPAR)** – the same for an inductance (bond
  wire, via, lead, ground return): parameter `L` (0.1n), netlisted as an
  ideal inductor, grey, not in the artwork.
* **Parasitic resistor (RPAR)** – the same for a resistance (contact,
  bond or via loss, leakage): parameter `R` (0.1), netlisted as a
  resistor, grey, not in the artwork.
* **Parasitic capacitor (CPAR)** – drawn in grey. A capacitor of the
  simulation only (coupling, pad, connector or bond capacitance): it is
  netlisted as an ideal capacitor but has no shape in the artwork (no
  footprint, no via, its pins not joined). One parameter, `C` (0.1p): a
  value, a VAR name or an expression.
* **Coupled inductors (LCOUP)** – pins 1+ 1− (primary, left) and 2+ 2−
  (secondary, right), dots on the + pins. `L1`, `L2`, coupling factor
  `K` (−1…1), M = K·√(L1·L2); netlisted as two inductors and a `K` line.
  As a real transformer: ratio √(L1/L2), magnetising K²·L1, leakage
  (1−K²)·L1.
* **Ideal transformer (XFMR)** – same pins, `Ratio` r = N1/N2:
  v1 = r·v2, i2 = −r·i1, Zin = r²·Zload, from DC up (an E and an F
  source). For both parts a 1 GΩ resistor joins 1− and 2− when they are
  on different nets, so a floating winding can be solved.
* **Semiconductors** carry their model parameters; each instance gets its
  own `.model` card. Empty parameters use the ngspice defaults.
* **Model files** – every device (DIODE, NPN, PNP, NMOS, PMOS, MESFET) also
  has `File` and `Model`. With `File` set, the built‑in model parameters are
  ignored (and hidden on the schematic) and the device uses a `.model` or
  `.subckt` from that SPICE file (looked up like a data file, relative to
  the design). *Browse...* in the parameter dialog lists the entries that
  fit the device. `Model` may be blank (the only entry that fits), `NAME`,
  or `NAME@SECTION` for an entry in a `.lib` section (corner libraries).
  * a `.model` must have the device's type (d, npn, pnp, nmos, pmos, nmf);
    the file is pulled in once with `.include` (or `.lib file section`).
  * a `.subckt` becomes an `X` instance with nodes in pin order: A K /
    C B E / D G S; a MOSFET subcircuit may have a 4th (bulk) node, tied to
    the source. Instance parameters the subcircuit declares (W, L, Area)
    are passed on.
  * two devices may not take the same name from different files/sections;
    a missing file or model, a wrong type or node count stops the
    simulation with a message.
* **Ideal lines** – `Z`, electrical length `E` (deg) at frequency `F`.
* **Microstrip** – `W` and `L`; substrate `H`/`Er` come from the first
  MSUB on the page (default 0.635 mm alumina, Er 9.8). Z0 and ε_eff are
  computed with the Hammerstad–Jensen formulas and the line is simulated
  as a lossless TEM line (dispersion and loss are not modelled).
* **C and L with Q** – leave `Q` blank for an ideal part. With a value,
  the inductor gets a series resistance R = 2πfL/Q(f) and the capacitor a
  parallel conductance G = 2πfC/Q(f). `Q` is given at frequency `F`;
  `Mode` sets Q(f): `prop` (default, Q·f/F: constant R or G, works in
  every analysis), `sqrt` (Q·√(f/F), skin effect) or `const` (Q at all
  frequencies). `sqrt` and `const` use ngspice's `hertz` variable, so they
  only add loss in AC and SP analyses.
* **Discontinuities** – `MSTEP` (width step, W1 at pin 1 and W2 at pin 2),
  `BEND` (90° square corner, W), `MBEND` (90° bend with a 50 % miter, W)
  and `MTEE` (T‑junction: W1/W2 main line, W3 branch at pin 3) become
  lumped series‑L / shunt‑C equivalent circuits, with the first MSUB as
  the substrate. The step and the tee use the quasi‑static closed‑form
  fits in Gupta et al., *Microstrip Lines and Slotlines*, ch. 3, roughly
  valid for 0.5 ≤ W/H ≤ 2 and 2.5 ≤ εr ≤ 15 (the tee capacitance fit is
  for εr = 9.9 and is scaled by ε_eff for other substrates). The bends use
  the Kirschning–Jansen–Koster fits (IEEE MTT‑S Digest 1983), the same as
  the Qucs MCORN and MMBEND models, valid for 0.2 ≤ W/H ≤ 6,
  2.36 ≤ εr ≤ 10.4 and f·H ≤ 12 GHz·mm. Some values come out negative, because they
  represent reference‑plane shifts. The widths must match the lines that
  are connected to them; the computed L and C appear as comments in the
  netlist.
* **Gap (MGAP)** – `W1` (pin 1), `W2` (pin 2), gap `S`. A π network:
  series Cs between the pins and C1, C2 to ground, from the
  Kirschning–Jansen–Koster fits (IEEE MTT‑S Digest 1983; Qucs MGAP),
  with C1, C2 derived from the open‑end capacitance (Kirschning–
  Jansen–Koster 1981; Qucs MOPEN) using the static Z0 and ε_eff. Fitted
  for 0.1 ≤ W/H ≤ 3, 0.1 ≤ S/H ≤ 2, W2/W1 ≤ 3, 6 ≤ εr ≤ 13 (a warning
  outside). Cs, C1 and C2 appear as a netlist comment. Lossless.
* **Coupled lines (MCLIN)** – two identical strips, `W`, gap `S`,
  length `L`; pins 1–2 upper strip, 4–3 lower strip (4 beside 1: in a
  coupler 1 in, 2 through, 4 coupled, 3 isolated). Even/odd mode
  impedances and ε_eff from the static Kirschning–Jansen formulas (IEEE
  MTT‑32, 1984; Qucs MCOUPLED), fitted for 0.1 ≤ W/H, S/H ≤ 10,
  εr ≤ 18 (a warning outside). Simulated as two ideal lines (Z0e/2,
  Z0o/2, each with its own delay) between lossless mode converters made
  of controlled sources: exact for the computed modes and valid in every
  analysis. Lossless, no dispersion, zero thickness, no end effects.
* **Curve (MCURVE)** – `W`, `Radius` (to the centre line), `Angle`
  (deg); pins left and bottom as BEND. One line of length Radius·|Angle|;
  the curvature is neglected (warning if Radius < 2·W).
* **Meander (MEANDER)** – `W`, `L` (one run), `S` (edge‑to‑edge spacing),
  `N` (runs), `Corner` (miter / square). N lines of length L joined by
  N−1 U‑turns, each a bend (MBEND or BEND), a line of length S and a
  bend. Trace length N·L + (N−1)(S+2W), size (L+2W) × (N·W+(N−1)·S). The
  coupling between runs is neglected (warning if S < H; keep S ≥ 2–3 H).
* **Taper (MTAPER)** – `W1` (pin 1), `W2` (pin 2), `L`, `Shape` (lin:
  width linear; exp: Z0 exponential, width by synthesis), hidden `Nseg`
  (20 sections, the width taken at the middle of each).
* **Interdigital capacitor (MICAP)** – `N` fingers of width `W`, length
  `L`, gap `G`. C[pF] = (εr+1)·L[µm]·((N−3)·A1 + A2) with
  A1 = 4.409e‑6·tanh(0.55·(H/W)^0.45), A2 = 9.92e‑6·tanh(0.52·(H/W)^0.5)
  (Alley 1970, as in Bahl), fitted for W = G (warning outside
  0.5 ≤ G/W ≤ 2). The finger area, a strip of width N·W+(N−1)·G, gives a
  series L = Z0·√εeff·L/(3c) and a capacitance to ground L·√εeff/(c·Z0),
  half at each pin. Lossless.
* **Radial stub (MRSTUB)** – one pin; `Ri` (radius at the feed), `Ro`,
  `Alpha` (deg). Radial‑line model of March (IEEE MTT‑33, 1985; the Qucs
  "March" MRSTUB model): line impedance η0·H/(α·r·√ε_eff), ε_eff of a
  microstrip of width (Ri+Ro)·sin(α/2). ngspice has no Bessel functions,
  so the line is simulated as 40 lossless sections with geometric radius
  steps; the resonance is within 0.05 % of the Bessel solution and the
  stub works in every analysis. Lossless, no fringing at the outer arc.
* **Spiral inductor (SPIRAL)** – `N` turns, inner diameter `Di`, width
  `W`, spacing `S`, `Shape` (square, hex, oct, circ); hidden `T` (35 µm),
  `Sigma` (5.8e7 S/m) and `Hg` (ground plane distance: blank = H, 0 = no
  ground). π model: series L and R(f), half of the trace capacitance to
  ground at each port. L is the Mohan current‑sheet formula (IEEE JSSC
  1999, as the Qucs SPIRALIND model), reduced for the ground plane by the
  mutual inductance with the image loops at 2·Hg. R(f) =
  Rdc·√(1 + K²·π·µ0·σ·T²·f) with the Qucs corner‑crowding factor K.
  Inter‑turn capacitance and dielectric loss are not modelled.
* **Packages** – `Pkg` on R, C, L: `SMD0402` / `SMD0603` (or `0402`,
  `0603`); on DIODE, NPN, PNP, NMOS, PMOS, MESFET: `SOT23` / `SOT323`.
  Each pin gets a pad (capacitance to ground computed on the MSUB;
  omitted without an MSUB or on a grounded pin) and a series inductance
  to the inner node where the part is connected. Typical values
  (`Lpkg` / `Cpkg` override them, 0 removes):

  | package | pad W×L | series / lead L | parallel C |
  |---|---|---|---|
  | SMD0402 | 0.6×0.5 mm | R, C 0.4 nH (split), L 0 | R 30 fF, C 0, L 0.10 pF |
  | SMD0603 | 0.9×0.8 mm | R, C 0.6 nH (split), L 0 | R 50 fF, C 0, L 0.15 pF |
  | SOT23 | 0.6×1.0 mm | 1.0 nH per lead | 60 fF per lead pair |
  | SOT323 | 0.4×0.65 mm | 0.6 nH per lead | 40 fF per lead pair |

## 3a. Hierarchy – sub-designs

* **SUB** (Misc group): `File` = a design file (relative to the design
  that holds it, `.dsn` may be omitted), `Params` = `name=value` items
  separated by spaces, commas or semicolons (no space inside a value).
* **Pins** = the PORTs of the sub-design, numbered 1…N without gaps
  (N ≤ 16): odd numbers on the left, even on the right, from the top.
  Inside, a port is only a pin: not grounded, one net per port.
* **Parameters** = the VAR variables of the sub-design. Params values
  are evaluated in the design that holds the block; the sub-design's
  variables are then evaluated in file order, so `Lq=L/2` follows an
  override of `L`. Variables not in Params keep their default.
* **Substrate**: the top‑level MSUB is used throughout; a sub-design's
  own MSUB applies when it is simulated alone (or no level above has
  one).
* The analyses, OPTIONS, displays and data files of a sub-design are
  ignored when it is used as a block, so each block remains a design
  that simulates on its own.
* **Netlist**: one `.subckt` per file and parameter set
  (`cl_section`, `cl_section_2`, …; instances with the same values
  share it), values on the `.subckt … params:` line; model cards and
  model files stay inside the sub-circuit. Up to 16 levels; recursion is
  an error.
* **Navigation**: select a SUB and press `h` (WINDOW > Push Into
  Sub-Design) to open it; `u` (WINDOW > Up to Parent Design) returns.
  Unsaved changes are offered for saving first; blocks follow the saved
  sub-design (a new port becomes a new pin).

## 4. Simulation

Place one or more simulation controllers and press **F5**
(PERFORM > Simulate). xMDS writes a netlist, runs `ngspice -b` in the
background (the GUI stays responsive, PERFORM > Stop aborts) and loads one
dataset per controller, named after the controller instance (`AC1`,
`SP1`, …). The DC operating point is annotated on the schematic
(SET > Annotate DC Voltages) until the circuit is modified.

As in ADS, a component can be taken out of the simulation without
removing it (select it, or with nothing selected click it):

* **Deactivate** – `x`, PERFORM > Activate/Deactivate: left out of the
  netlist, its pins open; drawn grey, crossed in red, marked OFF.
* **Deactivate and Short** – `Shift+X`, PERFORM > Deactivate and Short:
  left out, all its pins one node (an ideal short); drawn grey, crossed,
  a green line between its pins, marked SHORT.
* **Activate** – `x` again (`Shift+X` on a shorted one).

Any circuit part can be deactivated (lumped parts, lines, devices, data
files, SUBs) and the simulation controllers (not run by F5, the
optimizer, Monte Carlo or the sweep; `Shift+X` only deactivates them).
Ports, grounds, net names, VAR, MSUB, goals and text cannot. The netlist
has a comment in its place and `.options rshunt=1e12` (1 TΩ from every
node to ground, for a node left without a path to ground). The artwork
still draws the part. Saved as an `OFF` or `OFF short` line after the
`COMP` line (before 2.3 both read as deactivated).

SET > Show Node Names writes on every net its name in the netlist (a
net label, or `n1`, `n2`… in page order; ground is not marked), to read
the netlist or write `v(n2)`. The numbers can change when the circuit is
edited: label the nets that displays use.

* WINDOW > Simulation Log shows the ngspice output; it opens
  automatically when an analysis fails.
* The S‑parameter analysis of ngspice slows down very fast with the
  number of ports: 6 ports take a fraction of a second, 8 ports some 50
  times more (over a minute for 400 points). The status line says so
  above 6 ports; simulate independent circuits in separate designs.
* WINDOW > Netlist / Document shows the generated deck; File > Export
  Netlist saves it. `xmds -netlist file.dsn` prints it without X.

**Kept results.** After every simulation (F5) or Monte Carlo analysis
(F7) of a design with a file name, the results are written to
`name.res` next to `name.dsn` (Save As writes them under the new name).
Opening the design, or coming back up from a sub-design, reads them:
the displays, Monte Carlo runs and report and DC annotation are back
without simulating; the status line gives their date. The file holds a
fingerprint of the netlist: if the circuit, a value, a controller or a
file read into the netlist has changed since, the status line says
*results … loaded, but the design has changed since: press F5*.
Moving parts or editing texts and displays keeps them current.
PERFORM > Clear Results deletes the file; deleting it by hand is
harmless. Imported data files are not in it. Size: binary doubles,
~0.3 MB for a 300‑point S‑parameter sweep, 14 MB for 200 Monte Carlo
runs; runs over 64 MB in all are not kept.

## 4a. Optimization

Requires ASCO (`asco` on the PATH, or `XMDS_ASCO`, or SET > ASCO Path).

* **OPTIM** (Simulation group, one per design): `Var1`…`Var8` = `name
  min max [log]`, where name is an entry of a VAR block (its value is the
  starting point; min/max accept units and expressions); `Iter` (50)
  generations, `NP` population (blank = 10 per variable). Hidden:
  `Method` (DE strategy 1–10, 3), `F` (0.85), `CR` (1), `Seed` (3),
  `CostVar` (1e‑6, stop when the population's costs agree this well).
* **GOAL**: `Expr` (a trace expression, e.g. `db(S11)`), `Op` (`<`, `>`
  or `=`; also `<=`/`LE`, `>=`/`GE`, `EQ`), `Value`, `Start`/`Stop` (x
  range, blank = whole sweep), `Weight` (1), `DS` (dataset, blank = the
  first one). Complex expressions are compared by magnitude.
* Each GOAL is drawn as a **barrier** in the rectangular displays that
  plot the same expression on the same dataset: a thick line at `Value`
  over Start–Stop, in the colour of the trace, hatched on the forbidden
  side (above for `<`, below for `>`; `=` is a dashed line), labelled
  `GOAL1 < -20`. AUTO scaling keeps the barriers in view; they follow
  edits of the GOAL and VAR blocks at once.
* **Cost** = Σ Weight · mean(violation²) over each goal's points; 0 when
  every goal is met.
* The search stops as soon as a trial meets every goal (cost 0; ASCO's
  log then says "Ctrl-C key pressed", its way of ending on a zero cost).
* **F6** (PERFORM > Optimize) simulates once and checks the goals, then
  runs `asco -general` in `<tmpdir>/opt` in the background; the status
  line shows trials and best cost, WINDOW > Optimizer Log the ASCO
  output, PERFORM > Stop Optimization ends it. At the end the best
  values are shown; OK writes them into the VAR blocks (keeping units,
  Ctrl+Z undoes) and simulates. A result no better than the start is
  only reported.
* Each trial is `xmds -opteval design.dsn <original path> <host>.txt`:
  set the variables, netlist, ngspice, print `COST = …` and `GOALn =
  worst value`; ASCO minimizes COST (MIN) and monitors the goals (MON).
  Trial errors go to `opteval.err`.

## 4b. Monte Carlo analysis (yield)

* **MONTE** (Simulation group, one per design): `N` (100 random runs,
  at most 1000, besides the nominal run), `Var1`…`Var8` =
  `name tol [gauss|unif]` – name is a VAR entry (its value is the
  nominal), tol is relative (`5%`) or absolute with units (`20um`).
  Hidden: `Dist` (gauss, the default distribution), `Seed` (1), `Jobs`
  (parallel ngspice runs, blank = processors, max 16).
* unif: uniform in nominal ± tol; gauss: σ = tol/3, values beyond ± tol
  drawn again. Variables are independent; one variable used by several
  parts varies them together; VAR entries computed from a varied one
  follow it.
* **F7** (PERFORM > Monte Carlo): for each run the drawn values are put
  in the VAR entries while the netlist is written, ngspice runs in
  `<tmpdir>/mcJ`; PERFORM > Stop Monte Carlo discards the analysis.
* Results: the nominal run is the ordinary dataset; rectangular, Smith
  and polar displays draw every run as a thin line behind it (light
  tint of the trace colour, grey if the run misses a GOAL); legend
  "(+N runs)"; AUTO includes the runs; F5 replaces them.
* Yield: every GOAL on every run (as for the optimizer); the report
  (WINDOW > Monte Carlo / Sweep Report) gives, per variable, nominal, tolerance
  and drawn mean/σ/range; per goal, the fraction of runs meeting it and
  its worst value (nominal, mean, σ, range); the yield with its
  uncertainty √(Y(1−Y)/N).
* `xmds -monte design.dsn` runs it without X and prints the report.
* Example: `mc_lc_filter.dsn`, 0.1 dB Chebyshev LC low‑pass at 1 GHz,
  5 % L and C, 200 runs in ~5 s: yield 94.5 % ± 1.6 % (1000 runs:
  91.9 %). The optimized `opt_cheb.dsn` with ± 10 µm on widths and gaps
  has only 45 %: optimize with some margin.

## 4c. Parameter sweep

A PSWEEP controller (Simulation palette) simulates the design for each
value of one VAR entry, or for every pair of values of two:

| Parameter | Meaning |
|---|---|
| Var | the VAR entry to sweep (`Cshunt`) |
| Sweep | `lin` (Points values Start..Stop), `log` (constant ratio, Start/Stop > 0), `list` |
| Start, Stop, Points | first and last value, number of values (1–1000) |
| Values | for `list`: `1p 2.2p 4.7p` (filling it selects list) |
| Var2, Sweep2, Start2, Stop2, Points2, Values2 | optional second variable, same meaning |
| Jobs | parallel ngspice runs (hidden) |

* **F8** (PERFORM > Parameter Sweep) runs every enabled controller for
  the design as it is and for each value, in parallel;
  PERFORM > Stop Parameter Sweep stops.
* Displays: each value has a colour from blue (first) to red (last),
  listed under the traces; each trace keeps a line style (solid,
  dashed, dotted, dash‑dot); the design's own value is the thin black
  line (markers and TABLE read it); goal barriers stay.
* With Var2, the runs are every pair (Points × Points2, at most 1000,
  the first variable changing fastest). The colour still gives the
  value of Var; the shade gives Var2, from dark (its first value) to
  light (its last). A second legend line lists the Var2 values.
  The report has a column per variable and a blank line between the
  groups of Var2.
* The report (WINDOW > Monte Carlo / Sweep Report) gives for each value
  the worst value of every GOAL, ok / FAIL, and whether all are met.
* The runs are kept in the `.res` file; F5, F7 or F8 replace them. One
  PSWEEP per page.
* `xmds -sweep design.dsn` prints the report without X.
* Example: `sweep_lc_lpf.dsn`, Cshunt 1–6 pF: both goals are met from
  2 to 5 pF; `sweep2_lc_lpf.dsn` adds Lser = 4, 6, 8 nH (15 runs).

## 5. Displays

Presentation (or WINDOW > New Display) creates a display. Buttons:
**TRACES** (trace setup), **AXES** (manual limits, log X), **AUTO**
(autoscale), **CLR MKR**, **CSV** (export), and the type menu
**RECT / SMITH / POLAR / TABLE**.

Trace expressions are evaluated on the dataset given in the dialog
(blank = automatic) or with a `DATASET:` prefix:

```
db(S21)   S11   phase(S21)   unwrap(S21)   gd(S21)   vswr(S11)
zin(S11)  v(out)   db(v(out)/v(in))   i(v1)*1000   AC1:v(out)
```

Names: any vector of the dataset (double‑click in *Available vectors*
inserts it), bare node names (`out` = `v(out)`), `S21`, `S(2,1)`, `Y11`,
`Z22`, `freq`/`time`, `pi`, `j`. Operators `+ - * / ^`, complex arithmetic.
Functions: `db db10 dbm mag abs phase phaserad unwrap real imag conj sqrt
exp ln log10 sin cos tan vswr zin yin gd deriv rollett gmax stabin stabout
gainin gainout nf nfcirc`.

Rollett stability factor K = (1 − |S11|² − |S22|² + |Δ|²) / (2 |S12·S21|),
Δ = S11·S22 − S12·S21; the two-port is unconditionally stable when K > 1
and |Δ| < 1 (plot `mag(S11*S22-S12*S21)` next to it). `rollett()` uses
ports 1 and 2, `rollett(i,j)` ports i and j of a multi-port, and
`rollett(S11,S12,S21,S22)` any four expressions. It needs S-parameters
(an S-parameter sweep or a Touchstone file), e.g. `amp:rollett()`.
`gmax()` (or `gmax(i,j)`) is the maximum available gain where K > 1, the
maximum stable gain |S21/S12| elsewhere, in dB.

Stability and gain circles, drawn on a SMITH display, at one frequency f
of the sweep (`2G`, `2GHz`, `2e9`; interpolated between points), ports 1-2
or i, j as the last two arguments:

| Function | Circle |
|---|---|
| `stabin(f [,i,j])` | input (source) plane stability circle, \|Γout\| = 1 |
| `stabout(f [,i,j])` | output (load) plane stability circle, \|Γin\| = 1 |
| `gainin(G, f [,i,j])` | available gain circle of G dB (source plane) |
| `gainout(G, f [,i,j])` | power gain circle of G dB (load plane) |
| `nfcirc(NF, f)` | noise figure circle of NF dB (source plane), from the noise data |
| `nfcirc(NF, NFmin, Gopt, Rn)` | the same from given noise parameters (dB, dB, complex, Ω for Z0 = 50) |

Only the part inside the chart is drawn. A stability circle is hatched
on its unstable side (terminations giving |Γin| > 1 or |Γout| > 1);
when it lies entirely outside the chart the legend says "(outside the
chart: all stable)" or "(the whole chart is unstable)". A gain circle
entirely outside is marked "(outside the chart)". Choose Γs and ΓL on
the side of both circles without hatching;
`test/sample/fet_unstable.s2p` (synthetic, strongly unstable) shows
every case.

Noise: the noise block of a 2‑port Touchstone file (1.x: rows
`freq NFmin |Gopt| ang Rn/R` after the network data; 2.0:
`[Noise Data]`, Rn in Ω) gives the vectors `nfmin` (dB), `gopt` and `rn`
(Ω), interpolated onto the S‑parameter frequencies (undefined outside
the noise data). `nf()` is the noise figure (dB) with a reference
source, `nf(Gs)` with a source reflection Gs:
F = Fmin + 4 rn |Gs − Γopt|² / ((1 − |Gs|²) |1 + Γopt|²), rn = Rn/R.
`nfcirc(NF, f)` draws the Γs giving NF dB. ngspice 44's own noise
parameters (SP analysis) were found wrong and are not used. A gain above `gmax` at f is refused. Example:
`amp:stabout(0.5G)`, `amp:gainout(14,3G)`.

Mouse: left click places a marker (up to 4, readout in the plot; on a
Smith chart it shows |Γ|∠φ and Z), right click removes the last marker,
left drag on a RECT plot zooms (AUTO restores), double‑click opens the
trace setup, the wheel scrolls a TABLE. A TABLE without traces lists every
vector of the dataset (handy for the DC operating point).

## 6. Measured data – Touchstone import

TOOLS (or File) > *Import Touchstone (.sNp)...* loads a Touchstone file
(`.s1p`, `.s2p`, … `.sNp`) as a dataset, so measured or vendor data can be
plotted next to simulated results. The dataset is named after the file
(`amp.s2p` → `amp`) and a display opens: a Smith chart of S11 for a
one‑port, dB of all S‑parameters otherwise. Importing the same file again
reloads it (handy after a new measurement).

The dataset holds `frequency` and the complex vectors `s_1_1` … `s_N_N`,
just like an SP analysis, so every expression works on it:

```
amp:db(S21)          amp:gd(S21)          lpf_measured:S11
db(S21)  with "amp" typed in the trace dialog's Dataset field
```

To compare measurement and simulation put both traces in one display,
e.g. `db(S21)` (simulated, automatic dataset) and `lpf_measured:db(S21)`.
Automatic dataset selection prefers simulated sweeps, then imported files.

Supported: Touchstone 1.x and the usual 2.0 keywords (`[Version]`,
`[Number of Ports]`, `[Two-Port Data Order]`, `[Reference]`,
`[Network Data]`, `[Noise Data]`, `[End]`); option line
`# Hz|kHz|MHz|GHz S|Y|Z RI|MA|DB R z0` (default `# GHz S MA R 50`);
data spread over several lines; the noise block of two‑port files is
read as `nfmin`, `gopt`, `rn` (see the trace functions). Y and Z files are kept as `y_i_j` / `z_i_j` (in S / Ω) and
converted to S with the reference impedance. H/G parameters and
non‑`Full` matrix formats are not supported.

The design file remembers imported files (`DATAFILE` lines; a file next
to the design is stored with a relative path) and reloads them when the
design is opened; a file that cannot be found is reported and kept in the
design. *Remove Data File...* drops one. Simulation results are cleared
by PERFORM > Clear Results, imported data is not.

An imported dataset is for display; to simulate with a file, place it as
a component (below). `xmds -dump file.s2p` prints how a file was
understood.

### Export

TOOLS (or File) > Export Touchstone (.sNp): choose a dataset with a full
S matrix (SP results or imported data), the format (MA, DB, RI) and the
frequency unit; the proposed name is `<design>_<dataset>.sNp` next to the
design.

* Reference impedance: the PORT `Z` values (simulation) or the file's
  (imported data). Equal for all ports → Touchstone 1.1 (`# GHz S MA R
  50`); different → Touchstone 2.0 with `[Reference]` per port.
* Two ports: S11 S21 S12 S22 on one line; three or more: one matrix row
  per line, four pairs per line at most. 9 significant digits (round
  trip to 1e‑8); no noise data. Header comments name the design and the
  dataset.
* Command line: `xmds -touchstone design.dsn out.sNp [dataset] [MA|DB|RI]
  [Hz|kHz|MHz|GHz]` simulates and writes (first S dataset, MA, GHz by
  default).
* On import, a 2.0 `[Reference]` list with different values (also over
  several lines) is honoured: S is renormalised to the first value.

### Touchstone files as components (S1P, S2P)

The **Data** palette has `S1P` (one‑port) and `S2P` (two‑port) blocks;
the port reference is ground. Parameter `File` names the file, relative to
the design directory (the *Browse...* button in the parameter dialog
fills it in). The file is read every time the netlist is written, with the
same search order as `DATAFILE`; a missing file, an unreadable file or a
wrong number of ports stops the simulation with a message.

Each port j is a resistor z0 from the pin p_j to an internal node m_j and
a behavioural source V(m_j) = Σ_k S_jk(f)·(2V(p_k) − V(m_k)), which is
b = S·a written in voltages, so no matrix inversion is needed and
active, lossless or non‑reciprocal data work. Re(S) and Im(S)·1GHz/f are
`pwl(hertz, …)` tables; the j factor comes from an auxiliary inductor.

* At the file's frequencies the result is exact; between them Re S is
  interpolated linearly and Im S linearly in Im S/f.
* Above the data S is held, below it Re S is held and Im S goes to zero
  with f. A sweep outside the common data range of the page gives a
  warning in the status line after the simulation.
* `hertz` is 0 in OP, DC and TRAN, so the tables cannot work there; the
  rational model below is used instead (parameter `Model`).
* ngspice's SP analysis needs at least two PORTs, so test an S1P inside a
  two‑port circuit (e.g. as a shunt load) or with AC.

**Time domain (parameters `Model`, `Order`).** `Model=auto` (default)
uses the tables, or the rational model when the page has a TRAN
controller; `table` and `fit` force one of them (`fit` with an SP
controller shows how close the fit is). One netlist serves all the
controllers, so with `auto` an SP next to a TRAN also uses the fit.

* The model is S(s) ≈ D + Σ R_n/(s − p_n) with poles common to all S_jk,
  found by vector fitting (Gustavsen–Semlyen 1999, relaxed form 2006,
  fast QR form of Deschrijver 2008): starting pole pairs spread over the
  band, up to 12 relocations (zeros of the sigma function, unstable poles
  reflected), then D and the residues by least squares. A DC point
  (Re S at the lowest frequency) is added when the file has none.
* `Order` blank tries 0 (constant), 2, 4, … 80 poles and stops when the
  error no longer improves; a number fixes it (1–99).
* Passive data (largest singular value ≤ 1.01): the singular values of
  S(jω) are checked on the data, from 1e‑5 to 1e4 × fmax, at DC and at
  infinity; violations are removed by the smallest correction of the
  residues (repeated, damped); scaling is the last resort. Active data
  (amplifiers) only get stable poles.
* Circuit: per input k, each pole is one (real) or two (pair) state nodes
  with C = 1/|p|, resistors and VCCS driven by x_k = 2V(p_k) − V(m_k); the
  reflected-wave source sums D·x and the states. Linear elements only, so
  it works in every analysis. Fits are cached per file and order.
* The netlist comment gives the poles, the rms and max error, and the
  passivity result. Warnings: error above 1 % of max |S|; data starting
  above 2 % of the last frequency (below it, down to DC, the model is
  extrapolated). The data should span the spectrum of the signal edges
  (about 0.35/t_r and more) and start near DC.

`test/sample/snp_transient.dsn` drives `lpf_wideband.s2p` (the filter of
lpf_microstrip.dsn, 10 MHz–30 GHz, 601 points) and the same microstrip
circuit with a 1 V, 50 ps pulse: 32 poles, rms error 4.8e‑4; the outputs
differ by at most 4.7 mV on 0.56 V (1.4 mV with 200 ps edges, the rest
being the energy above 30 GHz); DC 0.49991 V against 0.5 V. `rc_series.s1p`
is fitted exactly (the 75 ps pole of the R‑C).

`test/sample/snp_cascade.dsn` cascades `amp.s2p` and `lpf_measured.s2p`
between two ports and overlays the individual responses: 16.27 dB at
1 GHz, 12.2 dB at 3 GHz (against 8.5 dB from adding the dB values,
because of the mismatch between the two).

## 6a. Artwork – DXF export

The artwork (the copper drawing of the board) is made from the circuit
page. Menu > Layout (or WINDOW > Artwork) opens the ARTWORK window:
REBUILD (after a change of the page), FIT, DXF... (write the file; the
name proposed is the design's with `.dxf`), REPORT (substrate, size,
warnings) and the unit of the file (mm, um, mil, inch). Wheel = zoom at
the pointer, drag = move, button 3 = fit; the status line shows the
position as in the DXF file. Also File / TOOLS > Export Artwork (DXF)
and, without X, `xmds -dxf design.dsn out.dxf [mm|um|mil|inch] [-nonames]`.

How it is made:

* each physical element gives its copper and, per pin, a port (point of
  the reference plane, direction, width);
* the element at the lowest numbered PORT is placed first, as its symbol
  is on the page; every element connected to a placed one is turned and
  moved so that its pin meets that pin and its strip goes on in the same
  direction – two lines in a row are always in line, only bends and
  curves turn. The way a bend, curve or tee branch turns (left or right)
  is that of its symbol (mirror it with `m` to turn the other way);
* three or more pins (or two and a PORT) on a net without MTEE are drawn
  at one point, each leaving in the direction of its pin on the page;
* a pin on the ground net gets a via (Ø 0.3 mm, less on narrow strips);
* unconnected parts of the page are stacked one below the other;
* a loop (ring, branch-line coupler) closes only if its lengths agree;
  otherwise the gap and angle are reported;
* values follow VAR and SUB Params; the substrate is the MSUB (the
  parent's in a block without one), else H = 0.635 mm, Er = 9.8 (used for
  TLIN/TLOC/TLSC, which are made into microstrip, and the exp taper).

Elements: MLIN/MLOC rectangle (MLSC with a via at the end); TLIN/TLOC/TLSC
the microstrip of their Z and E at F; MCLIN two strips; MSTEP and MGAP
draw nothing (the lines meet at their ports, S apart for MGAP); BEND the
W×W corner, MBEND the same with a 50 % miter; MCURVE an arc; MEANDER N runs
with U turns (ports in line with the first and last run); MTAPER linear or
exponential outline; MICAP bars and fingers; MTEE the junction (W3 long);
MRSTUB a sector; SPIRAL square/hex/oct/circ turns with an air bridge (layer
BRIDGE) from the inner end to a pad (pin 2); SUB the artwork of its
design; R, C, L a chip footprint (SMD0402 or SMD0603, 0603 size without
package); other parts a 0.5 mm pad per pin and the symbol outline. Not
drawn: sources, PORTs (marked), grounds, net names, parasitic
components (CPAR, LPAR, RPAR), controllers, VAR, MSUB, text.

The DXF file is AutoCAD R12 (AC1009), 2D, origin at the lower left of the
board outline, y upwards, in the chosen unit. Layers: `METAL` (copper,
closed polylines), `VIA` (circles), `BRIDGE`, `PARTS` (component
outlines), `PORTS` (reference plane and name), `TEXT` (element names),
`BOARD` (extent + 5 %, at least 1 mm). For a mask or Gerber file keep
METAL (and VIA). The polylines of adjacent elements touch or overlap;
they are not merged.

Warnings in the report: a junction without MTEE, a width change without
MSTEP, a loop that does not close (gap in mm), a missing MSUB, an element
whose values cannot be evaluated. The artwork cannot be edited in xMDS
(this version makes the export only): change the page, or edit the DXF
file in a CAD program.

## 7. Workbench – microstrip calculator

TOOLS > Microstrip Calculator (or Workbench). *Analyze* computes Z0,
electrical length and ε_eff from W and L; *Synthesize* computes W and L
from Z0 and E. Substrate values are taken from the page's MSUB.

## 8. Files

`.dsn` files are plain text: components (`COMP`/`P`), wires (`WIRE`), the
page geometry and the displays with their traces. Example designs are in
`test/sample/`:

* `rc_lowpass.dsn` – RC filter, OP + AC + TRAN
* `bjt_amp.dsn` – common‑emitter amplifier, DC annotation, gain and
  transient displays
* `lpf_microstrip.dsn` – stepped‑impedance microstrip low‑pass filter,
  S‑parameters with Smith chart
* `stub_notch.dsn` – 3 GHz open‑stub notch filter, with MSTEP/MTEE/BEND
  (ports 1–2) and with ideal junctions (ports 3–4): the notch moves from
  3.006 to 3.035 GHz
* `spiral_rstub.dsn` – 3‑turn square spiral (16.4 nH over the ground
  plane, 23.5 nH in free space, Q 105 at 1 GHz) and a radial stub
  notching a 50 Ω line at 4.10 GHz, on RO4003C
* `mclin_coupler.dsn` – 10 dB coupled‑line coupler at 2 GHz on RO4003C
  (W 0.95 mm, S 0.08 mm, L 23 mm): −10.05 dB at 1.99 GHz, isolation
  ~23 dB
* `cl_section.dsn` – one coupled‑line section with variables W, S, L
  (simulates alone: −14.45 dB at 2.4 GHz for the default values)
* `hier_cheb.dsn` – the Chebyshev filter of `cheb_bpf.dsn` built from
  six SUB instances of `cl_section.dsn`; identical S‑parameters
* `opt_lc_lpf.dsn` – the simplest optimization: one series L and one
  shunt C (variables Lser, Cshunt, start 5 nH / 2 pF, log ranges) for
  S11 < −12 dB up to 0.5 GHz and S21 < −15 dB above 2.5 GHz; F6 meets
  both after 106 trials (12.06 nH, 4.10 pF, −3 dB at ~1 GHz)
* `opt_cheb.dsn` – the hierarchical Chebyshev filter with gaps and
  lengths as variables, an OPTIM and three goals (|S11| < −20 dB from 2.3
  to 2.5 GHz, |S21| < −30 dB below 2.1 and above 2.7 GHz): F6 meets them
  all after 735 trials (~75 s), S1/S2/S3 0.098/0.760/1.102 mm, L1/L2/L3
  19.30/19.12/19.13 mm, return loss 11 → 20.2 dB
* `sweep_lc_lpf.dsn` – parameter sweep of the shunt capacitor of the
  `opt_lc_lpf` filter, 1–6 pF (F8)
* `sweep2_lc_lpf.dsn` – the same filter swept in two variables:
  Cshunt 1–5 pF and Lser 4, 6, 8 nH, 15 runs
* `mc_lc_filter.dsn` – Monte Carlo of a 5‑pole LC low‑pass filter with
  5 % parts: 200 runs, yield 94.5 % (GOAL1 return loss 15 dB met by
  94.5 % of the filters)
* `cheb_bpf.dsn` – fifth‑order Chebyshev band‑pass filter, 0.1 dB
  ripple, 2.4 GHz, 10 % bandwidth, six MCLIN sections on 0.813 mm
  RO4003C (W/S/L 1.38/0.13/19.63, 1.82/0.79/19.23, 1.85/1.06/19.18 mm,
  symmetric): −3 dB 2.265–2.529 GHz, −26 dB at 2.2 and 2.6 GHz; the
  ripple is 0.4 dB because the design equations are narrow‑band and the
  microstrip modes have different velocities
* `gap_resonator.dsn` – 5.4 mm half‑wave resonator between two gaps on
  0.635 mm alumina: S = 0.1 mm (Cs 33.4 fF) peaks at 9.945 GHz with a
  130 MHz bandwidth, S = 0.2 mm (Cs 24.9 fF) at 10.0 GHz with 70 MHz
* `ms_shapes.dsn` – on alumina: a 90° MCURVE (R 2 mm) feeding a
  mitered MEANDER of 5 runs of 4 mm (group delay 0.26 ns), an
  exponential MTAPER 50.7 → 25.8 Ω over 10 mm (S33 < −20 dB above
  4.4 GHz) and a MICAP DC block, 10 fingers of 1 mm, W = G = 50 µm
  (C 0.415 pF; S65 −12 dB at 1 GHz, −1.7 dB at 10 GHz)
* `xfmr_coupled.dsn` – 200 Ω to 50 Ω with an ideal transformer
  (r = 0.5, 0 dB) and with coupled inductors 1 µH : 4 µH, K = 0.95
  (−3 dB at 4.3 MHz and 150 MHz, 0.45 dB loss)
* `smd_lpf.dsn` – 1 GHz LC low‑pass with SMD0402 parts against ideal
  parts: cut‑off 0.92 vs 0.98 GHz, notches at 3.99 and 4.46 GHz
* `lc_q.dsn` – 100 MHz series resonator, L Q=50 and C Q=500 against ideal
  parts: 1.12 dB insertion loss
* `snp_cascade.dsn` – amp.s2p and lpf_measured.s2p as S2P components in
  cascade
* `snp_transient.dsn` – step response of `lpf_wideband.s2p` in TRAN
  (rational fit) against the microstrip circuit it came from
* `bjt_amp_lib.dsn` – the amplifier with the packaged transistor
  `NPN_PKG` from `models/generic_rf.lib` (6.03/2.04/1.28 V, 43.2 dB)
* `models/generic_rf.lib` (illustrative .model cards and subcircuits),
  `models/corners.lib` (one diode in .lib sections TYP/SLOW/FAST)
* `branchline.dsn` – 2 GHz branch‑line coupler with ideal lines
* `lpf_compare.dsn` – the low‑pass filter overlaid with
  `lpf_measured.s2p` (synthetic "measured" data, DB format)
* `amp.s2p` (2‑port MA with noise block), `rc_series.s1p` (normalized Z,
  RI), `series_r.s2p` (Touchstone 2.0, Y, 12_21 order: a series 50 Ω,
  S11 = 1/3, S21 = 2/3) – Touchstone import examples
* `fet_unstable.s2p` – synthetic, potentially unstable FET for the
  stability circles

## 9. Environment

* `XMDS_NGSPICE` – ngspice executable (also SET > ngspice Path).
* `XMDS_ASCO` – ASCO optimizer executable (also SET > ASCO Path).
* `TMPDIR` – where the temporary netlist/raw directory is created (removed
  on exit).
* X resources: class `XMds`, name `xmds`. Set them in `~/.Xdefaults`
  (then `xrdb -merge ~/.Xdefaults`) or with `-xrm 'XMds*canvas.background:
  ivory'`; an app-defaults file `XMds` *replaces* all the built-in
  defaults below. Standard options: `-display`, `-geometry` (1240x860),
  `-name`, `-iconic`.

  | Resource | Default | Sets |
  |---|---|---|
  | `*fontList` | `-misc-fixed-bold-r-normal--13-*-*-*-*-70-iso8859-1` | font of buttons, labels, menus, fields |
  | `*background` / `*foreground` | `#c6c6de` / `black` | every widget not set below |
  | `*highlightThickness` | 0 | focus frame |
  | `*desktop.background` | `#55555e` | desktop |
  | `*desktopIcon.background` | `#55555e` | disk icons and "+N more" (button and picture) |
  | `*XmTextField.background`, `*XmText.background`, `*XmList.background` | `#eeeeff` | entry fields, text windows, lists |
  | `*mdiTitleBar.background`, `*mdiTitle.background`, `*mdiButton.background` | `#a9a9d4` | title bar, title, _ O X buttons of internal windows |
  | `*mdiIcon.background` | `#b4b4d8` | iconified internal window |
  | `*canvas.background` | white | circuit page |
  | `*plotCanvas.background` | white | plot area |
  | `*artCanvas.background` | white | ARTWORK window drawing area |
  | `*statusLine.background` | `#c6c6de` | status line |
  | `*cmdButton.marginWidth/marginHeight/shadowThickness` | 4 / 1 / 2 | verb buttons |
  | `*menuButton.shadowThickness` | 2 | Menu panel, Done, More parts |
  | `*stripButton.marginWidth/marginHeight/shadowThickness/fontList` | 1 / 0 / 2 / as fontList | page strip buttons (SL, WI…) |
  | `*plotButton.marginHeight` | 0 | display buttons (TRACES…) |

  Other named widgets: `main`, `cmdBar`, `menuItem`, `menuToggle`,
  `leftPanel`, `panelFrame`, `frameTitle`, `menuRC`, `compForm`,
  `palItem`, `paletteRC` (part buttons named after the part), `mdiFrame`,
  `mdiWork`, `strip`, `plotBar`, `typeItem`, `statusBar`, `coords`,
  `dlgButton`, `field`. Not resources: the colours and fonts drawn inside
  the circuit page and the plots (symbols, wires, traces, grid; the
  background follows `canvas` / `plotCanvas.background`).
* Every built-in default above can be written in `~/.Xdefaults`, where
  it overrides the built-in value. `doc/XMds.Xdefaults` holds them all
  with comments: copy the lines to change, edit, `xrdb -merge
  ~/.Xdefaults`, restart. Keep `XMds` in front of each line (a bare
  `*background` recolours every X program). The file is complete, so it
  can also be installed as `/usr/share/X11/app-defaults/XMds`.
* Numbers always use a decimal point, whatever the locale.

## 10. Common messages

* *could not execute ASCO* – install ASCO or set `XMDS_ASCO` / SET >
  ASCO Path.
* *no OPTIM controller* / *no GOAL* / *W is not a variable of a VAR
  block* / *Var2: write name min max [log]* – fix the OPTIM and GOAL
  parts; *GOAL1: unknown vector* / *no point between Start and Stop* are
  found when F6 checks the goals.
* *the optimizer found no valid point* – every trial failed (see
  `opteval.err`); *No point better than the starting design* – stopped
  too early or the ranges allow nothing better.
* *There are no S-parameters to export* – simulate an SP analysis or
  import a Touchstone file first.
* *cannot find …* – the `File` of an S1P/S2P or device is not found
  relative to the design, as given, or next to the design: use *Browse...*.
* *amp.s2p has 2 port(s), S1P needs 1* – use the block matching the file.
* *warning: X: the rational fit of F is poor* – set a larger `Order` or
  check the data; *F starts at f Hz; the model is extrapolated below* –
  slow transients and the DC point are estimates; *Model must be auto,
  table or fit* / *Order must be a whole number from 1 to 99*.
* *X: cannot find sub-design F* / *ports must be numbered 1..N* / *port N
  is on the ground net* / *ports N and M are on the same net* / *uses
  itself (recursive hierarchy)* – fix the SUB file or the ports of the
  sub-design.
* *X: Params: … is not name=value* / *cannot evaluate …* – Params items
  are `name=value` with no space inside a value and known variables.
* *Only one RF Port is found* (simulation log) – ngspice's SP analysis
  needs at least two PORTs.
* *warning: SP1 sweeps outside the Touchstone data* – the sweep goes
  beyond the file's frequencies, where S is extrapolated.
* *2 models fit, set Model to one of: …* – choose one in `Model`.
* *model X is of type pnp, not NPN* / *subcircuit X has 4 node(s), NPN
  needs 3* – the model does not fit the device.
* *warning: X: W/H or S/H outside 0.1..10* – the coupled‑line formulas
  are extrapolated.
* *warning: X: outside the gap model range* / *warning: X: bad gap
  geometry* – an MGAP is extrapolated, or W1, W2, S are not positive (the
  gap is then left open).
* *warning: X: Radius < 2 W …* (MCURVE), *S < H: the coupling between
  the meander runs … is strong* (MEANDER), *the capacitance formula
  assumes a finger width W close to the gap G* (MICAP) – the model is
  used outside its range; take the result as an estimate.
* *warning: X: bad curve / meander / taper / interdigital capacitor
  geometry* – a size is not positive or N / Nseg is out of range; the
  part is replaced by a short (MICAP: by 1 aF).
* *X: coupling factor K must be between -1 and 1* / *X: Ratio must not
  be 0* – fix the LCOUP / XFMR value.
* *X: unknown package P* – `Pkg` must be SMD0402/SMD0603 on R, C, L,
  SOT23/SOT323 on a device, or blank.
* *X is already used from another file or .lib section* – one simulation
  can hold one definition per name; use the same corner for all devices.

## 11. Limitations

The artwork cannot be edited in xMDS and loops are not adjusted to close; no harmonic balance; Monte Carlo varies VAR
variables only, independently (no correlation), gauss or uniform; the optimizer varies at most eight top‑level VAR variables, one trial at a time; the
microstrip lines are quasi‑static and lossless and the discontinuities are
quasi‑static lumped approximations (90° bends only, square or 50 % mitered); the radial stub is lossless,
MCURVE is a straight line of the same length, MEANDER neglects the
coupling of its runs, MTAPER is stepped, MICAP is a static formula for
W = G; the spiral has no inter‑turn capacitance or dielectric loss, package
values are typical ones; the coupled lines MCLIN are symmetric, lossless and static; the
gap MGAP is lossless and static; the
transformer XFMR is ideal; losses only through the Q of C and L (and the
copper loss of the spiral); Touchstone components are one‑ and two‑port
only, exact in AC/SP and approximated by a rational fit in DC/TRAN; one circuit page per design (larger
circuits through sub-designs, at most 16 ports each, parameter values
that xMDS can evaluate).
