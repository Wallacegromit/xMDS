/*
 * xMDS - complib.c : component library
 *
 * Symbols are described with a tiny vector language (grid units,
 * y axis pointing down, origin = component reference point):
 *   l x1 y1 x2 y2 ...     polyline
 *   f x1 y1 x2 y2 ...     filled polygon
 *   r x0 y0 x1 y1         rectangle            R = filled
 *   c cx cy r             circle               C = filled
 *   a cx cy r start ext   arc (degrees, counter-clockwise on screen)
 *   t x y {l|c|r} text    text
 * Commands are separated by ';'.
 *
 * Netlist templates (see netlist.c):
 *   %n  instance name (prefixed by the template's first letter)
 *   %1..%8 node of pin k     %{P} numeric value of parameter P
 *   %[P] raw text of P       %m  model name    %% percent
 */
#include <string.h>
#include <strings.h>
#include "xmds.h"

#define SRC_BODY "c 0 0 1;l 0 -2 0 -1;l 0 1 0 2"
#define TWO_PIN  .npins = 2, .pins = {{-2,0},{2,0}}
#define VSRC_PIN .npins = 2, .pins = {{0,-2},{0,2}}, .pinname = {"+","-"}
#define FET_PIN  .npins = 3, .pins = {{1,-2},{-2,0},{1,2}}, .pinname = {"D","G","S"}
#define BJT_PIN  .npins = 3, .pins = {{1,-2},{-2,0},{1,2}}, .pinname = {"C","B","E"}
#define GND_LINES "l 0 0 0 0.6;l -0.8 0.6 0.8 0.6;l -0.5 0.9 0.5 0.9;l -0.2 1.2 0.2 1.2"
#define SIMBOX(txt) "r -2.5 -1 2.5 1;r -2.3 -0.8 2.3 0.8;t 0 0 c " txt

/* the model source of a part: radio buttons in the parameter editor
   (CompDef.model_types), and the parameters of each model */
#define CHOICE_RLC "int=Internal model|s2p=S2P file"
#define CHOICE_DEV "int=Internal model|s2p=S2P file|spice=SPICE model"
#define TYPE_RLC   {"Type", "", "the value of the part, or a Touchstone " \
                    "file", 0, 0}
#define TYPE_DEV   {"Type", "", "built-in, Touchstone file (S2P) or SPICE " \
                    "model file", 0, 0}
#define FILE_SNP   {"File", "", "Touchstone file (.s2p), relative to the " \
                    "design", 1, 0}
#define FILE_SPICE {"File", "", "SPICE model file (.model / .subckt), " \
                    "relative to the design", 1, 0}
#define MODEL_NAME {"Model", "", "Model or subcircuit name in File " \
                    "(blank = the only one)", 1, 0}
#define SECTION_SPICE {"Section", "", ".lib section of File to load, as " \
                       "in .lib \"File\" Section (blank = the section of " \
                       "the model); corners: tt ff ss fs sf", 1, 0}

const char *palettes[] = {
    "Lumped", "Sources", "Devices", "T-Lines", "Data", "Simulation", "Misc"
};
int npalettes = sizeof(palettes) / sizeof(palettes[0]);

CompDef complib[] = {
/* ------------------------------ lumped ------------------------------ */
{ .name = "R", .descr = "Resistor", .palette = "Lumped", .prefix = "R",
  .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -1 0 -0.83 -0.4 -0.5 0.4 -0.17 -0.4 0.17 0.4 0.5 -0.4 "
            "0.83 0.4 1 0 2 0",
  .spice = "R%n %1 %2 %{R}",
  .model_types = CHOICE_RLC,
  .params = { TYPE_RLC,
              {"R", "50", "Resistance (Ohm)", 1, 0},
              {"Pkg", "", "Package: blank (none) | SMD0402 | SMD0603",
               1, 0},
              {"Lpkg", "", "Package series L (H), blank = typical",
               0, 0},
              {"Cpkg", "", "Package parallel C (F), blank = typical",
               0, 0},
              FILE_SNP } },

{ .name = "C", .descr = "Capacitor", .palette = "Lumped", .prefix = "C",
  .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -0.2 0;l 0.2 0 2 0;l -0.2 -0.7 -0.2 0.7;"
            "l 0.2 -0.7 0.2 0.7",
  .spice = "C%n %1 %2 %{C}",
  .model_types = CHOICE_RLC,
  .params = { TYPE_RLC,
              {"C", "1p", "Capacitance (F)", 1, 0},
              {"Q", "", "Quality factor, blank = ideal (parallel loss)",
               1, 0},
              {"F", "1G", "Frequency at which Q is given (Hz)",
               0, 0},
              {"Mode", "prop", "Q(f): prop (Q~f) | sqrt (Q~sqrt f) | const",
               0, 0},
              {"Pkg", "", "Package: blank (none) | SMD0402 | SMD0603",
               1, 0},
              {"Lpkg", "", "Package series L (H), blank = typical",
               0, 0},
              {"Cpkg", "", "Package parallel C (F), blank = typical",
               0, 0},
              FILE_SNP } },

{ .name = "RPAR", .descr = "Parasitic resistor (simulated, not in the artwork)",
  .palette = "Lumped", .prefix = "RP", .kind = CK_NORMAL, TWO_PIN,
  .parasitic = 1,
  .symbol = "l -2 0 -1 0 -0.83 -0.4 -0.5 0.4 -0.17 -0.4 0.17 0.4 0.5 -0.4 "
            "0.83 0.4 1 0 2 0",
  .spice = "R%n %1 %2 %{R}",
  .params = { {"R", "0.1", "Parasitic resistance (Ohm): simulated, no shape "
                           "in the artwork", 1, 0} } },

{ .name = "CPAR", .descr = "Parasitic capacitor (simulated, not in the artwork)",
  .palette = "Lumped", .prefix = "CP", .kind = CK_NORMAL, TWO_PIN,
  .parasitic = 1,
  .symbol = "l -2 0 -0.2 0;l 0.2 0 2 0;l -0.2 -0.7 -0.2 0.7;"
            "l 0.2 -0.7 0.2 0.7",
  .spice = "C%n %1 %2 %{C}",
  .params = { {"C", "0.1p", "Parasitic capacitance (F): simulated, no shape "
                            "in the artwork", 1, 0} } },

{ .name = "L", .descr = "Inductor", .palette = "Lumped", .prefix = "L",
  .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -1.2 0;a -0.9 0 0.3 180 -180;a -0.3 0 0.3 180 -180;"
            "a 0.3 0 0.3 180 -180;a 0.9 0 0.3 180 -180;l 1.2 0 2 0",
  .spice = "L%n %1 %2 %{L}",
  .model_types = CHOICE_RLC,
  .params = { TYPE_RLC,
              {"L", "1n", "Inductance (H)", 1, 0},
              {"Q", "", "Quality factor, blank = ideal (series loss)",
               1, 0},
              {"F", "1G", "Frequency at which Q is given (Hz)",
               0, 0},
              {"Mode", "prop", "Q(f): prop (Q~f) | sqrt (Q~sqrt f) | const",
               0, 0},
              {"Pkg", "", "Package: blank (none) | SMD0402 | SMD0603",
               1, 0},
              {"Lpkg", "", "Package series L (H), blank = typical",
               0, 0},
              {"Cpkg", "", "Package parallel C (F), blank = typical",
               0, 0},
              FILE_SNP } },

#define FOUR_PIN .npins = 4, .pins = {{-2,-1},{-2,1},{2,-1},{2,1}}, \
                 .pinname = {"1+","1-","2+","2-"}
{ .name = "LPAR", .descr = "Parasitic inductor (simulated, not in the artwork)",
  .palette = "Lumped", .prefix = "LP", .kind = CK_NORMAL, TWO_PIN,
  .parasitic = 1,
  .symbol = "l -2 0 -1.2 0;a -0.9 0 0.3 180 -180;a -0.3 0 0.3 180 -180;"
            "a 0.3 0 0.3 180 -180;a 0.9 0 0.3 180 -180;l 1.2 0 2 0",
  .spice = "L%n %1 %2 %{L}",
  .params = { {"L", "0.1n", "Parasitic inductance (H): simulated, no shape "
                            "in the artwork", 1, 0} } },

{ .name = "LCOUP", .descr = "Coupled inductors", .palette = "Lumped",
  .prefix = "K", .kind = CK_NORMAL, FOUR_PIN,
  .symbol = "l -2 -1 -0.6 -1;l -2 1 -0.6 1;l 2 -1 0.6 -1;l 2 1 0.6 1;"
            "a -0.6 -0.75 0.25 90 -180;a -0.6 -0.25 0.25 90 -180;a -0.6 0.25 0.25 90 -180;a -0.6 0.75 0.25 90 -180;"
            "a 0.6 -0.75 0.25 90 180;a 0.6 -0.25 0.25 90 180;a 0.6 0.25 0.25 90 180;a 0.6 0.75 0.25 90 180;"
            "C -1.1 -0.65 0.12;C 1.1 -0.65 0.12",
  .params = { {"L1", "1u", "Primary inductance (pins 1+ 1-)", 1, 0},
              {"L2", "1u", "Secondary inductance (pins 2+ 2-)", 1, 0},
              {"K", "0.9", "Coupling factor, -1 <= K <= 1", 1, 0} } },

{ .name = "XFMR", .descr = "Ideal transformer", .palette = "Lumped",
  .prefix = "TR", .kind = CK_NORMAL, FOUR_PIN,
  .symbol = "l -2 -1 -0.6 -1;l -2 1 -0.6 1;l 2 -1 0.6 -1;l 2 1 0.6 1;"
            "a -0.6 -0.75 0.25 90 -180;a -0.6 -0.25 0.25 90 -180;a -0.6 0.25 0.25 90 -180;a -0.6 0.75 0.25 90 -180;"
            "a 0.6 -0.75 0.25 90 180;a 0.6 -0.25 0.25 90 180;a 0.6 0.25 0.25 90 180;a 0.6 0.75 0.25 90 180;"
            "l -0.1 -1.1 -0.1 1.1;l 0.1 -1.1 0.1 1.1;C -1.1 -0.65 0.12;C 1.1 -0.65 0.12",
  .params = { {"Ratio", "1", "Turns ratio r = N1/N2 = V1/V2 = I2/I1", 1, 0} } },

{ .name = "GND", .descr = "Ground", .palette = "Lumped", .prefix = "GND",
  .kind = CK_GROUND, .npins = 1, .pins = {{0,0}},
  .symbol = GND_LINES },

{ .name = "PORT", .descr = "Port (S-parameter / AC source)",
  .palette = "Lumped", .prefix = "P",
  .kind = CK_PORT, .npins = 1, .pins = {{0,0}},
  .symbol = "r -2.6 -0.6 -1.2 0.6;l -1.2 0 0 0;l -2.3 -0.3 -1.5 0.3;"
            "l -2.3 0.3 -1.5 -0.3",
  .params = { {"Num", "1", "Port number (1..N)", 1, 0},
              {"Z", "50", "Reference impedance (Ohm)", 1, 0},
              {"Vac", "auto", "AC drive (V), auto = 1 for port 1", 0, 0} } },

{ .name = "NAME", .descr = "Net name", .palette = "Lumped", .prefix = "N",
  .kind = CK_NETLABEL, .npins = 1, .pins = {{0,0}},
  .symbol = "l 0 0 0 -0.6;l -0.4 -0.6 0.4 -0.6",
  .params = { {"Net", "out", "Net name", 1, 0} } },

/* ------------------------------ sources ----------------------------- */
{ .name = "VDC", .descr = "DC voltage source", .palette = "Sources",
  .prefix = "V", .kind = CK_NORMAL, VSRC_PIN,
  .symbol = SRC_BODY ";l -0.25 -0.5 0.25 -0.5;l 0 -0.75 0 -0.25;"
            "l -0.25 0.5 0.25 0.5",
  .spice = "V%n %1 %2 dc %{Vdc}",
  .params = { {"Vdc", "1", "DC voltage (V)", 1, 0} } },

{ .name = "IDC", .descr = "DC current source", .palette = "Sources",
  .prefix = "I", .kind = CK_NORMAL, VSRC_PIN,
  .symbol = SRC_BODY ";l 0 -0.6 0 0.4;f 0 0.7 -0.25 0.25 0.25 0.25",
  .spice = "I%n %1 %2 dc %{Idc}",
  .params = { {"Idc", "1m", "DC current (A), flows + to - inside", 1, 0} } },

{ .name = "VAC", .descr = "AC voltage source", .palette = "Sources",
  .prefix = "V", .kind = CK_NORMAL, VSRC_PIN,
  .symbol = SRC_BODY ";a -0.25 0 0.25 180 -180;a 0.25 0 0.25 180 180",
  .spice = "V%n %1 %2 dc %{Vdc} ac %{Vac} %{Phase}",
  .params = { {"Vac", "1", "AC magnitude (V)", 1, 0},
              {"Phase", "0", "AC phase (deg)", 0, 0},
              {"Vdc", "0", "DC value (V)", 0, 0} } },

{ .name = "IAC", .descr = "AC current source", .palette = "Sources",
  .prefix = "I", .kind = CK_NORMAL, VSRC_PIN,
  .symbol = SRC_BODY ";l 0 -0.6 0 0.4;f 0 0.7 -0.25 0.25 0.25 0.25;"
            "a 0.45 -0.3 0.15 180 -180;a 0.75 -0.3 0.15 180 180",
  .spice = "I%n %1 %2 dc %{Idc} ac %{Iac} %{Phase}",
  .params = { {"Iac", "1m", "AC magnitude (A)", 1, 0},
              {"Phase", "0", "AC phase (deg)", 0, 0},
              {"Idc", "0", "DC value (A)", 0, 0} } },

{ .name = "VSIN", .descr = "Sine voltage source (transient)",
  .palette = "Sources", .prefix = "V", .kind = CK_NORMAL, VSRC_PIN,
  .symbol = SRC_BODY ";a -0.3 0 0.3 180 -180;a 0.3 0 0.3 180 180;"
            "l -0.8 -1.4 -0.4 -1.4;l -0.6 -1.6 -0.6 -1.2",
  .spice = "V%n %1 %2 dc %{Voff} ac %{Vac} sin(%{Voff} %{Vamp} %{Freq} "
           "%{Delay} %{Damp} %{Phase})",
  .params = { {"Vamp", "1", "Amplitude (V)", 1, 0},
              {"Freq", "1G", "Frequency (Hz)", 1, 0},
              {"Voff", "0", "Offset (V)", 0, 0},
              {"Delay", "0", "Delay (s)", 0, 0},
              {"Damp", "0", "Damping factor (1/s)", 0, 0},
              {"Phase", "0", "Phase (deg)", 0, 0},
              {"Vac", "0", "AC magnitude for AC analysis (V)", 0, 0} } },

{ .name = "VPULSE", .descr = "Pulse voltage source", .palette = "Sources",
  .prefix = "V", .kind = CK_NORMAL, VSRC_PIN,
  .symbol = SRC_BODY ";l -0.6 0.3 -0.25 0.3 -0.25 -0.3 0.25 -0.3 0.25 0.3 "
            "0.6 0.3",
  .spice = "V%n %1 %2 pulse(%{V1} %{V2} %{Td} %{Tr} %{Tf} %{Pw} %{Per})",
  .params = { {"V1", "0", "Initial value (V)", 1, 0},
              {"V2", "1", "Pulsed value (V)", 1, 0},
              {"Td", "0", "Delay (s)", 0, 0},
              {"Tr", "1n", "Rise time (s)", 0, 0},
              {"Tf", "1n", "Fall time (s)", 0, 0},
              {"Pw", "10n", "Pulse width (s)", 1, 0},
              {"Per", "20n", "Period (s)", 1, 0} } },

{ .name = "VPWL", .descr = "Piece-wise linear source", .palette = "Sources",
  .prefix = "V", .kind = CK_NORMAL, VSRC_PIN,
  .symbol = SRC_BODY ";l -0.6 0.4 -0.2 -0.4 0.2 0.1 0.6 -0.3",
  .spice = "V%n %1 %2 pwl(%[Points])",
  .params = { {"Points", "0 0 1n 1 10n 1", "t1 v1 t2 v2 ...", 1, 0} } },

{ .name = "VCVS", .descr = "Voltage controlled voltage source",
  .palette = "Sources", .prefix = "E", .kind = CK_NORMAL,
  .npins = 4, .pins = {{-2,-1},{-2,1},{2,-1},{2,1}},
  .pinname = {"in+","in-","out+","out-"},
  .symbol = "l -2 -1 -1.2 -1;l -2 1 -1.2 1;l -1.6 -0.6 -1.3 -0.6;"
            "l -1.45 -0.75 -1.45 -0.45;l -1.6 0.6 -1.3 0.6;"
            "l 1 -0.7 1.7 0 1 0.7 0.3 0 1 -0.7;l 1 -0.7 1 -1 2 -1;"
            "l 1 0.7 1 1 2 1;l 0.85 -0.25 1.15 -0.25;l 1 -0.4 1 -0.1;"
            "l 0.85 0.3 1.15 0.3;r -1.2 -1.5 1.9 1.5",
  .spice = "E%n %3 %4 %1 %2 %{G}",
  .params = { {"G", "10", "Voltage gain (V/V)", 1, 0} } },

{ .name = "VCCS", .descr = "Voltage controlled current source",
  .palette = "Sources", .prefix = "G", .kind = CK_NORMAL,
  .npins = 4, .pins = {{-2,-1},{-2,1},{2,-1},{2,1}},
  .pinname = {"in+","in-","out+","out-"},
  .symbol = "l -2 -1 -1.2 -1;l -2 1 -1.2 1;l -1.6 -0.6 -1.3 -0.6;"
            "l -1.45 -0.75 -1.45 -0.45;l -1.6 0.6 -1.3 0.6;"
            "c 1 0 0.6;l 1 -0.6 1 -1 2 -1;l 1 0.6 1 1 2 1;"
            "l 1 -0.35 1 0.2;f 1 0.4 0.8 0.1 1.2 0.1;r -1.2 -1.5 1.9 1.5",
  .spice = "G%n %3 %4 %1 %2 %{Gm}",
  .params = { {"Gm", "0.1", "Transconductance (S)", 1, 0} } },

/* ------------------------------ devices ----------------------------- */
{ .name = "DIODE", .descr = "Diode", .palette = "Devices", .prefix = "D",
  .kind = CK_NORMAL, TWO_PIN, .pinname = {"A","K"},
  .symbol = "l -2 0 -0.4 0;l 0.4 0 2 0;f -0.4 -0.5 -0.4 0.5 0.4 0;"
            "l 0.4 -0.5 0.4 0.5",
  .spice = "D%n %1 %2 %m area=%{Area}", .modtype = "D",
  .model_types = CHOICE_DEV,
  .params = { TYPE_DEV,
              {"Area", "1", "Area factor", 0, 0},
              FILE_SPICE,
              MODEL_NAME,
              SECTION_SPICE,
              {"Pkg", "", "Package: blank (none) | SOT23 | SOT323",
               1, 0},
              {"Lpkg", "", "Lead inductance (H), blank = typical",
               0, 0},
              {"Cpkg", "", "Lead-to-lead capacitance (F), blank = typical",
               0, 0},
              {"IS", "1e-14", "Saturation current (A)", 1, 1},
              {"N", "1", "Emission coefficient", 0, 1},
              {"RS", "0", "Series resistance (Ohm)", 0, 1},
              {"CJO", "0", "Zero bias junction capacitance (F)", 0, 1},
              {"VJ", "1", "Junction potential (V)", 0, 1},
              {"M", "0.5", "Grading coefficient", 0, 1},
              {"TT", "0", "Transit time (s)", 0, 1},
              {"BV", "", "Reverse breakdown voltage (V)", 0, 1} } },

{ .name = "NPN", .descr = "NPN bipolar transistor", .palette = "Devices",
  .prefix = "Q", .kind = CK_NORMAL, BJT_PIN,
  .symbol = "l -2 0 -0.4 0;l -0.4 -0.8 -0.4 0.8;l -0.4 -0.35 1 -1.1 1 -2;"
            "l -0.4 0.35 1 1.1 1 2;f 0.85 1.02 0.40 1.01 0.59 0.66;"
            "c 0.2 0 1.3",
  .spice = "Q%n %1 %2 %3 %m %{Area}", .modtype = "NPN",
  .model_types = CHOICE_DEV,
  .params = { TYPE_DEV,
              {"Area", "1", "Area factor", 0, 0},
              FILE_SPICE,
              MODEL_NAME,
              SECTION_SPICE,
              {"Pkg", "", "Package: blank (none) | SOT23 | SOT323",
               1, 0},
              {"Lpkg", "", "Lead inductance (H), blank = typical",
               0, 0},
              {"Cpkg", "", "Lead-to-lead capacitance (F), blank = typical",
               0, 0},
              {"IS", "1e-16", "Saturation current (A)", 0, 1},
              {"BF", "100", "Forward beta", 1, 1},
              {"BR", "1", "Reverse beta", 0, 1},
              {"VAF", "", "Forward Early voltage (V)", 0, 1},
              {"RB", "", "Base resistance (Ohm)", 0, 1},
              {"RE", "", "Emitter resistance (Ohm)", 0, 1},
              {"RC", "", "Collector resistance (Ohm)", 0, 1},
              {"CJE", "", "B-E zero bias capacitance (F)", 0, 1},
              {"CJC", "", "B-C zero bias capacitance (F)", 0, 1},
              {"TF", "", "Forward transit time (s)", 0, 1},
              {"TR", "", "Reverse transit time (s)", 0, 1} } },

{ .name = "PNP", .descr = "PNP bipolar transistor", .palette = "Devices",
  .prefix = "Q", .kind = CK_NORMAL, BJT_PIN,
  .symbol = "l -2 0 -0.4 0;l -0.4 -0.8 -0.4 0.8;l -0.4 -0.35 1 -1.1 1 -2;"
            "l -0.4 0.35 1 1.1 1 2;f 0.02 0.58 0.28 0.94 0.47 0.59;"
            "c 0.2 0 1.3",
  .spice = "Q%n %1 %2 %3 %m %{Area}", .modtype = "PNP",
  .model_types = CHOICE_DEV,
  .params = { TYPE_DEV,
              {"Area", "1", "Area factor", 0, 0},
              FILE_SPICE,
              MODEL_NAME,
              SECTION_SPICE,
              {"Pkg", "", "Package: blank (none) | SOT23 | SOT323",
               1, 0},
              {"Lpkg", "", "Lead inductance (H), blank = typical",
               0, 0},
              {"Cpkg", "", "Lead-to-lead capacitance (F), blank = typical",
               0, 0},
              {"IS", "1e-16", "Saturation current (A)", 0, 1},
              {"BF", "100", "Forward beta", 1, 1},
              {"BR", "1", "Reverse beta", 0, 1},
              {"VAF", "", "Forward Early voltage (V)", 0, 1},
              {"RB", "", "Base resistance (Ohm)", 0, 1},
              {"RE", "", "Emitter resistance (Ohm)", 0, 1},
              {"RC", "", "Collector resistance (Ohm)", 0, 1},
              {"CJE", "", "B-E zero bias capacitance (F)", 0, 1},
              {"CJC", "", "B-C zero bias capacitance (F)", 0, 1},
              {"TF", "", "Forward transit time (s)", 0, 1},
              {"TR", "", "Reverse transit time (s)", 0, 1} } },

{ .name = "NMOS", .descr = "N-channel MOSFET (level 1)",
  .palette = "Devices", .prefix = "M", .kind = CK_NORMAL, FET_PIN,
  .symbol = "l -2 0 -0.6 0;l -0.6 -0.7 -0.6 0.7;l -0.3 -0.8 -0.3 -0.4;"
            "l -0.3 -0.2 -0.3 0.2;l -0.3 0.4 -0.3 0.8;l -0.3 -0.6 1 -0.6 1 -2;"
            "l -0.3 0.6 1 0.6 1 2;l -0.3 0 1 0 1 0.6;"
            "f -0.3 0 0.15 -0.2 0.15 0.2",
  .spice = "M%n %1 %2 %3 %3 %m W=%{W} L=%{L}", .modtype = "NMOS",
  .model_types = CHOICE_DEV,
  .params = { TYPE_DEV,
              {"W", "10u", "Channel width (m)", 1, 0},
              {"L", "1u", "Channel length (m)", 1, 0},
              FILE_SPICE,
              MODEL_NAME,
              SECTION_SPICE,
              {"Pkg", "", "Package: blank (none) | SOT23 | SOT323",
               1, 0},
              {"Lpkg", "", "Lead inductance (H), blank = typical",
               0, 0},
              {"Cpkg", "", "Lead-to-lead capacitance (F), blank = typical",
               0, 0},
              {"LEVEL", "1", "Model level", 0, 1},
              {"VTO", "0.7", "Threshold voltage (V)", 0, 1},
              {"KP", "100u", "Transconductance (A/V^2)", 0, 1},
              {"LAMBDA", "0.02", "Channel length modulation (1/V)", 0, 1},
              {"GAMMA", "", "Bulk threshold (V^0.5)", 0, 1},
              {"CGSO", "", "G-S overlap capacitance (F/m)", 0, 1},
              {"CGDO", "", "G-D overlap capacitance (F/m)", 0, 1},
              {"TOX", "", "Oxide thickness (m)", 0, 1} } },

{ .name = "PMOS", .descr = "P-channel MOSFET (level 1)",
  .palette = "Devices", .prefix = "M", .kind = CK_NORMAL, FET_PIN,
  .symbol = "l -2 0 -0.6 0;l -0.6 -0.7 -0.6 0.7;l -0.3 -0.8 -0.3 -0.4;"
            "l -0.3 -0.2 -0.3 0.2;l -0.3 0.4 -0.3 0.8;l -0.3 -0.6 1 -0.6 1 -2;"
            "l -0.3 0.6 1 0.6 1 2;l -0.3 0 1 0 1 0.6;"
            "f 0.3 0 -0.15 -0.2 -0.15 0.2",
  .spice = "M%n %1 %2 %3 %3 %m W=%{W} L=%{L}", .modtype = "PMOS",
  .model_types = CHOICE_DEV,
  .params = { TYPE_DEV,
              {"W", "20u", "Channel width (m)", 1, 0},
              {"L", "1u", "Channel length (m)", 1, 0},
              FILE_SPICE,
              MODEL_NAME,
              SECTION_SPICE,
              {"Pkg", "", "Package: blank (none) | SOT23 | SOT323",
               1, 0},
              {"Lpkg", "", "Lead inductance (H), blank = typical",
               0, 0},
              {"Cpkg", "", "Lead-to-lead capacitance (F), blank = typical",
               0, 0},
              {"LEVEL", "1", "Model level", 0, 1},
              {"VTO", "-0.7", "Threshold voltage (V)", 0, 1},
              {"KP", "50u", "Transconductance (A/V^2)", 0, 1},
              {"LAMBDA", "0.02", "Channel length modulation (1/V)", 0, 1},
              {"GAMMA", "", "Bulk threshold (V^0.5)", 0, 1},
              {"CGSO", "", "G-S overlap capacitance (F/m)", 0, 1},
              {"CGDO", "", "G-D overlap capacitance (F/m)", 0, 1},
              {"TOX", "", "Oxide thickness (m)", 0, 1} } },

{ .name = "MESFET", .descr = "GaAs MESFET (Statz)", .palette = "Devices",
  .prefix = "Z", .kind = CK_NORMAL, FET_PIN,
  .symbol = "l -2 0 -0.3 0;l -0.3 -0.8 -0.3 0.8;l -0.3 -0.6 1 -0.6 1 -2;"
            "l -0.3 0.6 1 0.6 1 2;f -0.3 0 -0.8 -0.22 -0.8 0.22",
  .spice = "Z%n %1 %2 %3 %m %{Area}", .modtype = "NMF",
  .model_types = CHOICE_DEV,
  .params = { TYPE_DEV,
              {"Area", "1", "Area factor", 0, 0},
              FILE_SPICE,
              MODEL_NAME,
              SECTION_SPICE,
              {"Pkg", "", "Package: blank (none) | SOT23 | SOT323",
               1, 0},
              {"Lpkg", "", "Lead inductance (H), blank = typical",
               0, 0},
              {"Cpkg", "", "Lead-to-lead capacitance (F), blank = typical",
               0, 0},
              {"VTO", "-1.5", "Pinch-off voltage (V)", 1, 1},
              {"BETA", "0.05", "Transconductance (A/V^2)", 1, 1},
              {"B", "0.3", "Doping tail parameter (1/V)", 0, 1},
              {"ALPHA", "2", "Saturation parameter (1/V)", 0, 1},
              {"LAMBDA", "0.05", "Channel length modulation (1/V)", 0, 1},
              {"RD", "1", "Drain resistance (Ohm)", 0, 1},
              {"RS", "1", "Source resistance (Ohm)", 0, 1},
              {"CGS", "0.3p", "G-S capacitance (F)", 0, 1},
              {"CGD", "0.05p", "G-D capacitance (F)", 0, 1},
              {"PB", "0.8", "Gate junction potential (V)", 0, 1} } },

/* ------------------------------ t-lines ----------------------------- */
{ .name = "TLIN", .descr = "Ideal transmission line", .palette = "T-Lines",
  .prefix = "T", .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -1.4 0;l 1.4 0 2 0;r -1.4 -0.35 1.4 0.35",
  .params = { {"Z", "50", "Characteristic impedance (Ohm)", 1, 0},
              {"E", "90", "Electrical length (deg)", 1, 0},
              {"F", "1G", "Reference frequency (Hz)", 1, 0} } },

{ .name = "TLOC", .descr = "Ideal open circuited stub",
  .palette = "T-Lines", .prefix = "T", .kind = CK_NORMAL,
  .npins = 1, .pins = {{-2,0}},
  .symbol = "l -2 0 -1.4 0;r -1.4 -0.35 1.4 0.35",
  .params = { {"Z", "50", "Characteristic impedance (Ohm)", 1, 0},
              {"E", "90", "Electrical length (deg)", 1, 0},
              {"F", "1G", "Reference frequency (Hz)", 1, 0} } },

{ .name = "TLSC", .descr = "Ideal short circuited stub",
  .palette = "T-Lines", .prefix = "T", .kind = CK_NORMAL,
  .npins = 1, .pins = {{-2,0}},
  .symbol = "l -2 0 -1.4 0;r -1.4 -0.35 1.4 0.35;l 1.4 0 1.9 0 1.9 0.6;"
            "l 1.4 0.6 2.4 0.6;l 1.65 0.85 2.15 0.85",
  .params = { {"Z", "50", "Characteristic impedance (Ohm)", 1, 0},
              {"E", "90", "Electrical length (deg)", 1, 0},
              {"F", "1G", "Reference frequency (Hz)", 1, 0} } },

{ .name = "MSUB", .descr = "Microstrip substrate", .palette = "T-Lines",
  .prefix = "MSUB", .kind = CK_MSUB, .npins = 0,
  .symbol = "r -2.5 -1 2.5 1;t 0 -0.35 c MSUB;R -2.2 0.4 2.2 0.7",
  .params = { {"H", "0.635mm", "Substrate thickness", 1, 0},
              {"Er", "9.8", "Relative permittivity", 1, 0} } },

{ .name = "MLIN", .descr = "Microstrip line", .palette = "T-Lines",
  .prefix = "TL", .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -1.4 0;l 1.4 0 2 0;R -1.4 -0.3 1.4 0.3",
  .params = { {"W", "0.6mm", "Strip width", 1, 0},
              {"L", "10mm", "Line length", 1, 0} } },

{ .name = "MLOC", .descr = "Microstrip open stub", .palette = "T-Lines",
  .prefix = "TL", .kind = CK_NORMAL, .npins = 1, .pins = {{-2,0}},
  .symbol = "l -2 0 -1.4 0;R -1.4 -0.3 1.4 0.3",
  .params = { {"W", "0.6mm", "Strip width", 1, 0},
              {"L", "10mm", "Stub length", 1, 0} } },

{ .name = "MLSC", .descr = "Microstrip shorted stub (via)",
  .palette = "T-Lines", .prefix = "TL", .kind = CK_NORMAL,
  .npins = 1, .pins = {{-2,0}},
  .symbol = "l -2 0 -1.4 0;R -1.4 -0.3 1.4 0.3;l 1.4 0 1.9 0 1.9 0.6;"
            "l 1.4 0.6 2.4 0.6;l 1.65 0.85 2.15 0.85",
  .params = { {"W", "0.6mm", "Strip width", 1, 0},
              {"L", "10mm", "Stub length", 1, 0} } },

{ .name = "MCLIN", .descr = "Coupled microstrip lines", .palette = "T-Lines",
  .prefix = "CL", .kind = CK_NORMAL,
  .npins = 4, .pins = {{-2,-1},{2,-1},{2,1},{-2,1}},
  .symbol = "l -2 -1 -1.4 -1;l 1.4 -1 2 -1;l -2 1 -1.4 1;l 1.4 1 2 1;"
            "R -1.4 -1.3 1.4 -0.7;R -1.4 0.7 1.4 1.3;"
            "t -1.75 -1.45 c 1;t 1.75 -1.45 c 2;t 1.75 1.65 c 3;t -1.75 1.65 c 4",
  .params = { {"W", "0.6mm", "Width of each strip", 1, 0},
              {"S", "0.3mm", "Gap between the strips", 1, 0},
              {"L", "10mm", "Length", 1, 0} } },

{ .name = "MSTEP", .descr = "Microstrip width step",
  .palette = "T-Lines", .prefix = "STEP", .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -1.4 0;l 1.4 0 2 0;R -1.4 -0.55 0 0.55;R 0 -0.25 1.4 0.25",
  .params = { {"W1", "1.2mm", "Strip width at pin 1", 1, 0},
              {"W2", "0.6mm", "Strip width at pin 2", 1, 0} } },

{ .name = "MGAP", .descr = "Microstrip series gap",
  .palette = "T-Lines", .prefix = "GAP", .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -1.4 0;l 1.4 0 2 0;f -1.4 -0.35 -0.2 -0.35 -0.2 0.35 -1.4 0.35;"
            "f 0.2 -0.35 1.4 -0.35 1.4 0.35 0.2 0.35",
  .params = { {"W1", "0.6mm", "Strip width at pin 1", 1, 0},
              {"W2", "0.6mm", "Strip width at pin 2", 1, 0},
              {"S", "0.1mm", "Gap between the strips", 1, 0} } },

{ .name = "BEND", .descr = "Microstrip 90 degree bend (corner)",
  .palette = "T-Lines", .prefix = "BEND", .kind = CK_NORMAL,
  .npins = 2, .pins = {{-2,0},{0,2}},
  .symbol = "l -2 0 -1.4 0;l 0 1.4 0 2;"
            "f -1.4 -0.3 0.3 -0.3 0.3 1.4 -0.3 1.4 -0.3 0.3 -1.4 0.3",
  .params = { {"W", "0.6mm", "Strip width", 1, 0} } },

{ .name = "MBEND", .descr = "Microstrip 90 degree mitered bend",
  .palette = "T-Lines", .prefix = "MB", .kind = CK_NORMAL,
  .npins = 2, .pins = {{-2,0},{0,2}},
  .symbol = "l -2 0 -1.4 0;l 0 1.4 0 2;"
            "f -1.4 -0.3 -0.3 -0.3 0.3 0.3 0.3 1.4 -0.3 1.4 -0.3 0.3 -1.4 0.3",
  .params = { {"W", "0.6mm", "Strip width", 1, 0} } },

{ .name = "MCURVE", .descr = "Microstrip curved line (arc)",
  .palette = "T-Lines", .prefix = "CRV", .kind = CK_NORMAL,
  .npins = 2, .pins = {{-2,0},{0,2}},
  .symbol = "l -2 0 -1.4 0;l 0 1.4 0 2;"
            "f -1.4 -0.3 -1.1 -0.27 -0.82 -0.2 -0.55 -0.07 -0.31 0.1 -0.1 0.31 "
            "0.07 0.55 0.2 0.82 0.27 1.1 0.3 1.4 -0.3 1.4 -0.32 1.21 -0.37 1.02 "
            "-0.45 0.85 -0.56 0.69 -0.69 0.56 -0.85 0.45 -1.02 0.37 -1.21 0.32 "
            "-1.4 0.3",
  .params = { {"W", "0.6mm", "Strip width", 1, 0},
              {"Radius", "2mm", "Radius of the centre line", 1, 0},
              {"Angle", "90", "Angle of the arc (deg)", 1, 0} } },

{ .name = "MEANDER", .descr = "Microstrip meander line",
  .palette = "T-Lines", .prefix = "MEA", .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -1.5 0 -1.5 -1 -0.9 -1 -0.9 1 -0.3 1 -0.3 -1 0.3 -1 "
            "0.3 1 0.9 1 0.9 -1 1.5 -1 1.5 0 2 0",
  .params = { {"W", "0.6mm", "Strip width", 1, 0},
              {"L", "5mm", "Length of each straight run", 1, 0},
              {"S", "1mm", "Gap between adjacent runs", 1, 0},
              {"N", "5", "Number of runs", 1, 0},
              {"Corner", "miter", "miter | square", 1, 0} } },

{ .name = "MTAPER", .descr = "Microstrip tapered line",
  .palette = "T-Lines", .prefix = "TAP", .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -1.4 0;l 1.4 0 2 0;f -1.4 -0.6 1.4 -0.2 1.4 0.2 -1.4 0.6",
  .params = { {"W1", "1.2mm", "Strip width at pin 1", 1, 0},
              {"W2", "0.3mm", "Strip width at pin 2", 1, 0},
              {"L", "10mm", "Length", 1, 0},
              {"Shape", "lin", "lin (width) | exp (impedance)", 1, 0},
              {"Nseg", "20", "Number of sections of the model", 0, 0} } },

{ .name = "MICAP", .descr = "Microstrip interdigital capacitor",
  .palette = "T-Lines", .prefix = "IDC", .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -1.4 0;l 1.4 0 2 0;R -1.4 -1 -1.15 1;R 1.15 -1 1.4 1;"
            "R -1.15 -0.85 0.8 -0.65;R -0.8 -0.4 1.15 -0.2;"
            "R -1.15 0.05 0.8 0.25;R -0.8 0.5 1.15 0.7",
  .params = { {"W", "0.1mm", "Finger width", 1, 0},
              {"G", "0.1mm", "Gap between fingers", 1, 0},
              {"L", "1mm", "Overlap length of the fingers", 1, 0},
              {"N", "8", "Number of fingers", 1, 0} } },

{ .name = "MTEE", .descr = "Microstrip T junction",
  .palette = "T-Lines", .prefix = "TEE", .kind = CK_NORMAL,
  .npins = 3, .pins = {{-2,0},{2,0},{0,2}},
  .symbol = "l -2 0 -1.4 0;l 1.4 0 2 0;l 0 1.4 0 2;"
            "f -1.4 -0.3 1.4 -0.3 1.4 0.3 0.25 0.3 0.25 1.4 -0.25 1.4 "
            "-0.25 0.3 -1.4 0.3",
  .params = { {"W1", "0.6mm", "Strip width at pin 1", 1, 0},
              {"W2", "0.6mm", "Strip width at pin 2", 1, 0},
              {"W3", "0.6mm", "Strip width at pin 3 (branch)", 1, 0} } },

{ .name = "MRSTUB", .descr = "Microstrip radial stub",
  .palette = "T-Lines", .prefix = "RS", .kind = CK_NORMAL,
  .npins = 1, .pins = {{-2,0}},
  .symbol = "l -2 0 -1.4 0;f -1.4 0 0.9 -1.33 1.15 -0.9 1.3 -0.45 1.35 0 "
            "1.3 0.45 1.15 0.9 0.9 1.33",
  .params = { {"Ri", "0.5mm", "Inner radius (at the feed)", 1, 0},
              {"Ro", "5mm", "Outer radius", 1, 0},
              {"Alpha", "60", "Angle (deg)", 1, 0} } },

{ .name = "SPIRAL", .descr = "Planar spiral inductor",
  .palette = "T-Lines", .prefix = "SPL", .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -1.2 0 -1.2 -1.2 1.2 -1.2 1.2 1.0 -0.9 1.0 -0.9 -0.9 "
            "0.9 -0.9 0.9 0.7 -0.6 0.7 -0.6 -0.6 0.6 -0.6 0.6 0.4 -0.3 0.4 "
            "-0.3 -0.3 0.3 -0.3 0.3 0;l 0.3 0 2 0",
  .params = { {"N", "3", "Number of turns", 1, 0},
              {"Di", "1mm", "Inner diameter (side of the inner turn)", 1, 0},
              {"W", "0.25mm", "Strip width", 1, 0},
              {"S", "0.25mm", "Spacing between turns", 1, 0},
              {"Shape", "square", "square | hex | oct | circ", 1, 0},
              {"T", "35um", "Metal thickness", 0, 0},
              {"Sigma", "5.8e7", "Conductivity (S/m)", 0, 0},
              {"Hg", "", "Height above the ground plane, blank = substrate H, 0 = no ground", 0, 0} } },

/* ------------------------------- data ------------------------------- */
/* Model: table = exact frequency tables (AC / SP only); fit = rational
   model from vector fitting (every analysis); auto = fit when the page
   has a TRAN controller. Order: number of poles, blank = automatic */
#define SNP_MODEL_PARAMS \
    {"Model", "auto", "auto | table | fit (fit: rational model, valid in TRAN)", 0, 0}, \
    {"Order", "", "Poles of the fit, blank = automatic", 0, 0}
#define SNP_GND "l 0 1 0 1.4;l -0.6 1.4 0.6 1.4;l -0.35 1.65 0.35 1.65;" \
                "l -0.1 1.9 0.1 1.9"
{ .name = "S1P", .descr = "One-port Touchstone data (.s1p)",
  .palette = "Data", .prefix = "S", .kind = CK_NORMAL,
  .npins = 1, .pins = {{-2,0}},
  .symbol = "l -2 0 -1.4 0;r -1.4 -1 1.4 1;t 0 0 c S1P;" SNP_GND,
  .params = { {"File", "", "Touchstone file, relative to the design", 1, 0},
              SNP_MODEL_PARAMS } },

{ .name = "S2P", .descr = "Two-port Touchstone data (.s2p)",
  .palette = "Data", .prefix = "S", .kind = CK_NORMAL, TWO_PIN,
  .symbol = "l -2 0 -1.4 0;l 1.4 0 2 0;r -1.4 -1 1.4 1;t 0 0 c S2P;"
            "t -1.75 -0.45 c 1;t 1.75 -0.45 c 2;" SNP_GND,
  .params = { {"File", "", "Touchstone file, relative to the design", 1, 0},
              SNP_MODEL_PARAMS } },

/* ---------------------------- simulation ---------------------------- */
{ .name = "OP", .descr = "DC operating point", .palette = "Simulation",
  .prefix = "OP", .kind = CK_SIM, .npins = 0,
  .symbol = SIMBOX("DC OP") },

{ .name = "DCSWEEP", .descr = "DC sweep", .palette = "Simulation",
  .prefix = "DC", .kind = CK_SIM, .npins = 0,
  .symbol = SIMBOX("DC SWEEP"),
  .params = { {"Source", "V1", "Swept source instance", 1, 0},
              {"Start", "0", "Start value", 1, 0},
              {"Stop", "5", "Stop value", 1, 0},
              {"Step", "0.1", "Step", 1, 0} } },

{ .name = "AC", .descr = "AC small signal analysis", .palette = "Simulation",
  .prefix = "AC", .kind = CK_SIM, .npins = 0,
  .symbol = SIMBOX("AC"),
  .params = { {"Sweep", "dec", "dec | oct | lin", 1, 0},
              {"Points", "101", "Points (per decade/octave or total)", 1, 0},
              {"Start", "1k", "Start frequency (Hz)", 1, 0},
              {"Stop", "1G", "Stop frequency (Hz)", 1, 0} } },

{ .name = "TRAN", .descr = "Transient analysis", .palette = "Simulation",
  .prefix = "TRAN", .kind = CK_SIM, .npins = 0,
  .symbol = SIMBOX("TRAN"),
  .params = { {"Step", "10p", "Print step (s)", 1, 0},
              {"Stop", "10n", "Stop time (s)", 1, 0},
              {"Start", "0", "Start of output (s)", 0, 0},
              {"MaxStep", "", "Maximum internal step (s)", 0, 0} } },

{ .name = "SP", .descr = "S-parameter analysis", .palette = "Simulation",
  .prefix = "SP", .kind = CK_SIM, .npins = 0,
  .symbol = SIMBOX("S-PARAM"),
  .params = { {"Sweep", "lin", "lin | dec | oct", 1, 0},
              {"Points", "201", "Points", 1, 0},
              {"Start", "100M", "Start frequency (Hz)", 1, 0},
              {"Stop", "10G", "Stop frequency (Hz)", 1, 0} } },

{ .name = "OPTIONS", .descr = "Simulator options", .palette = "Simulation",
  .prefix = "OPT", .kind = CK_OPTIONS, .npins = 0,
  .symbol = SIMBOX("OPTIONS"),
  .params = { {"Temp", "27", "Temperature (C)", 1, 0},
              {"Reltol", "", "Relative tolerance", 0, 0},
              {"Gmin", "", "Minimum conductance", 0, 0},
              {"Other", "", "Other options (name=value ...)", 0, 0} } },

{ .name = "OPTIM", .descr = "Optimizer (ASCO)", .palette = "Simulation",
  .prefix = "OPTIM", .kind = CK_OPTIM, .npins = 0,
  .symbol = SIMBOX("OPTIM"),
  .params = { {"Iter", "50", "Maximum number of generations", 1, 0},
              {"NP", "", "Population size (blank = 10 x number of variables)", 1, 0},
              {"Var1", "", "Variable: name min max [log]  (name of a VAR entry)", 1, 0},
              {"Var2", "", "name min max [log]", 1, 0},
              {"Var3", "", "name min max [log]", 1, 0},
              {"Var4", "", "name min max [log]", 1, 0},
              {"Var5", "", "name min max [log]", 1, 0},
              {"Var6", "", "name min max [log]", 1, 0},
              {"Var7", "", "name min max [log]", 1, 0},
              {"Var8", "", "name min max [log]", 1, 0},
              {"Method", "3", "DE strategy 1..10 (3 = DE/rand-to-best/1/exp)", 0, 0},
              {"F", "0.85", "DE step size F (0..2)", 0, 0},
              {"CR", "1", "DE crossover factor CR (0..1)", 0, 0},
              {"Seed", "3", "Random seed", 0, 0},
              {"CostVar", "1e-6", "Stop when the cost variance falls below", 0, 0} } },

{ .name = "PSWEEP", .descr = "Parameter sweep", .palette = "Simulation",
  .prefix = "SW", .kind = CK_OPTIM, .npins = 0,
  .symbol = SIMBOX("PSWEEP"),
  .params = { {"Var", "", "VAR entry to sweep (its name)", 1, 0},
              {"Sweep", "lin", "lin | log | list", 1, 0},
              {"Start", "", "First value (lin, log)", 1, 0},
              {"Stop", "", "Last value (lin, log)", 1, 0},
              {"Points", "5", "Number of values (lin, log)", 1, 0},
              {"Values", "", "list: the values, e.g. 1p 2.2p 4.7p", 1, 0},
              {"Var2", "", "Second VAR entry (optional): every pair of values is run", 1, 0},
              {"Sweep2", "lin", "lin | log | list (second variable)", 1, 0},
              {"Start2", "", "First value of Var2", 1, 0},
              {"Stop2", "", "Last value of Var2", 1, 0},
              {"Points2", "3", "Number of values of Var2", 1, 0},
              {"Values2", "", "list: the values of Var2", 1, 0},
              {"Jobs", "", "Parallel ngspice runs (blank = the ngspice cores, XMDS_CORES; else the processors, max 16)", 0, 0} } },

{ .name = "MONTE", .descr = "Monte Carlo analysis", .palette = "Simulation",
  .prefix = "MC", .kind = CK_OPTIM, .npins = 0,
  .symbol = SIMBOX("MONTE"),
  .params = { {"N", "100", "Number of random runs (1..1000), besides the nominal one", 1, 0},
              {"Var1", "", "Variable: name tol [gauss|unif]  (tol: 5% or absolute, e.g. 20um)", 1, 0},
              {"Var2", "", "name tol [gauss|unif]", 1, 0},
              {"Var3", "", "name tol [gauss|unif]", 1, 0},
              {"Var4", "", "name tol [gauss|unif]", 1, 0},
              {"Var5", "", "name tol [gauss|unif]", 1, 0},
              {"Var6", "", "name tol [gauss|unif]", 1, 0},
              {"Var7", "", "name tol [gauss|unif]", 1, 0},
              {"Var8", "", "name tol [gauss|unif]", 1, 0},
              {"Dist", "gauss", "Default distribution: gauss (sigma = tol/3, within +-tol) or unif", 0, 0},
              {"Seed", "1", "Random seed (same seed, same draws)", 0, 0},
              {"Jobs", "", "Parallel ngspice runs (blank = the ngspice cores, XMDS_CORES; else the processors, max 16)", 0, 0} } },

{ .name = "GOAL", .descr = "Optimization goal", .palette = "Simulation",
  .prefix = "GOAL", .kind = CK_OPTIM, .npins = 0,
  .symbol = SIMBOX("GOAL"),
  .params = { {"Expr", "db(S21)", "Trace expression (as in a display)", 1, 0},
              {"Op", ">", "< (below), > (above) or = (equal to) Value", 1, 0},
              {"Value", "-1", "Target value", 1, 0},
              {"Start", "", "Range start on the x axis (blank = first point)", 1, 0},
              {"Stop", "", "Range stop on the x axis (blank = last point)", 1, 0},
              {"Weight", "1", "Weight of this goal in the cost", 1, 0},
              {"DS", "", "Dataset = controller name (blank = the first one)", 1, 0} } },

/* ------------------------------- misc ------------------------------- */
{ .name = "VAR", .descr = "Variables (.param)", .palette = "Misc",
  .prefix = "VAR", .kind = CK_VAR, .npins = 0,
  .symbol = SIMBOX("VAR"),
  .params = { {"V1", "x=1", "name=value (use {x} in values)", 1, 0},
              {"V2", "", "name=value", 1, 0},
              {"V3", "", "name=value", 1, 0},
              {"V4", "", "name=value", 1, 0},
              {"V5", "", "name=value", 1, 0},
              {"V6", "", "name=value", 1, 0} } },

{ .name = "SUB", .descr = "Sub-design (hierarchical block)", .palette = "Misc",
  .prefix = "X", .kind = CK_NORMAL, .npins = 0,
  .symbol = "r -2.4 -1 2.4 1;r -2.2 -0.8 2.2 0.8;t 0 0.35 c SUB",
  .params = { {"File", "", "Sub-design file (.dsn); its PORTs are the pins", 1, 0},
              {"Params", "", "Variable overrides: name=value ...", 1, 0} } },

{ .name = "SPICE", .descr = "Raw SPICE statements", .palette = "Misc",
  .prefix = "SPICE", .kind = CK_SPICE, .npins = 0,
  .symbol = SIMBOX("SPICE"),
  .params = { {"L1", "", "SPICE line", 1, 0},
              {"L2", "", "SPICE line", 1, 0},
              {"L3", "", "SPICE line", 1, 0},
              {"L4", "", "SPICE line", 1, 0},
              {"L5", "", "SPICE line", 1, 0},
              {"L6", "", "SPICE line", 1, 0} } },

{ .name = "TEXT", .descr = "Annotation text", .palette = "Misc",
  .prefix = "TXT", .kind = CK_TEXT, .npins = 0,
  .symbol = "t 0 0 c Abc",
  .params = { {"Text", "Comment", "Text (use \\n for new line)", 1, 0} } },
};

int ncomplib = sizeof(complib) / sizeof(complib[0]);

void complib_init(void)
{
    int i;
    for (i = 0; i < ncomplib; i++) complib_finish_def(&complib[i]);
}

/* parameter count and bounding box of a definition */
void complib_finish_def(CompDef *d)
{
    int k;
    {
        double bb[4];
        for (k = 0; k < MAXPARAMS && d->params[k].name; k++)
            ;
        d->nparams = k;
        symbol_extent(d->symbol, bb);
        for (k = 0; k < d->npins; k++) {
            if (d->pins[k][0] < bb[0]) bb[0] = d->pins[k][0];
            if (d->pins[k][1] < bb[1]) bb[1] = d->pins[k][1];
            if (d->pins[k][0] > bb[2]) bb[2] = d->pins[k][0];
            if (d->pins[k][1] > bb[3]) bb[3] = d->pins[k][1];
        }
        if (bb[2] - bb[0] < 0.5) { bb[0] -= 0.25; bb[2] += 0.25; }
        if (bb[3] - bb[1] < 0.5) { bb[1] -= 0.25; bb[3] += 0.25; }
        memcpy(d->bbox, bb, sizeof bb);
    }
}

const CompDef *complib_find(const char *name)
{
    int i;
    for (i = 0; i < ncomplib; i++)
        if (!strcasecmp(complib[i].name, name)) return &complib[i];
    return NULL;
}

int param_index(const CompDef *d, const char *pname)
{
    int i;
    for (i = 0; i < d->nparams; i++)
        if (!strcasecmp(d->params[i].name, pname)) return i;
    return -1;
}

/* the parameter shown as radio buttons in the editor (the model source),
   -1 when the part has no choice */
int param_choice(const CompDef *d)
{
    if (!d->model_types || !*d->model_types) return -1;
    return param_index(d, "Type");
}
