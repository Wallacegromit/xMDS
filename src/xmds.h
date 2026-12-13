/*
 * xMDS - a remake of the HP 85150B Microwave Design System
 *        user interface, written with X11 and Motif only.
 *        Circuit simulation is delegated to ngspice.
 *
 * xmds.h : common types and prototypes
 */
#ifndef XMDS_H
#define XMDS_H

#include <stdio.h>
#include <X11/Intrinsic.h>
#include <Xm/Xm.h>

#define XMDS_VERSION "2.3d"

#define MAXPINS     16
#define MAXPARAMS   24
#define NAMELEN     32
#define VALLEN      128
#define MAXTRACE    8
#define MAXMARKER   4
#define EXPRLEN     200
#define MAXDATAFILE 16

/* ------------------------------------------------------------------ */
/* component library                                                  */
/* ------------------------------------------------------------------ */
typedef enum {
    CK_NORMAL,      /* ordinary netlisted element               */
    CK_GROUND,      /* ground symbol, pin is node 0             */
    CK_PORT,        /* S-parameter / AC port, referenced to gnd */
    CK_NETLABEL,    /* named net                                */
    CK_SIM,         /* simulation controller                    */
    CK_VAR,         /* .param block                             */
    CK_SPICE,       /* raw spice text                           */
    CK_OPTIONS,     /* .options                                 */
    CK_MSUB,        /* microstrip substrate definition          */
    CK_TEXT,        /* free annotation text                     */
    CK_OPTIM        /* optimizer controller (OPTIM) and GOAL    */
} CompKind;

typedef struct {
    const char *name;
    const char *def;
    const char *help;
    int         vis;    /* displayed on the schematic            */
    int         model;  /* goes into the .model card             */
} ParamDef;

typedef struct CompDef {
    const char *name;       /* library id                         */
    const char *descr;      /* human readable                     */
    const char *palette;    /* palette group                      */
    const char *prefix;     /* default instance name prefix       */
    CompKind    kind;
    int         npins;
    int         pins[MAXPINS][2];
    const char *pinname[MAXPINS];
    const char *symbol;     /* vector drawing (see symbol.c)      */
    int         parasitic;  /* simulated, not in the artwork; grey */
    const char *spice;      /* netlist template (see netlist.c)   */
    const char *modtype;    /* .model type or NULL                */
    /* the models the part can use, as radio buttons in the editor:
       "int=Internal model|s2p=S2P file|spice=SPICE model";
       NULL = the built-in model only (see param_choice()) */
    const char *model_types;
    int         nparams;
    ParamDef    params[MAXPARAMS];
    /* computed */
    double      bbox[4];    /* x0 y0 x1 y1 in grid units          */
} CompDef;

extern CompDef     complib[];
extern int         ncomplib;
extern const char *palettes[];
extern int         npalettes;

void           complib_init(void);
void           complib_finish_def(CompDef *d);
const CompDef *complib_find(const char *name);
int            param_index(const CompDef *d, const char *pname);
int            param_choice(const CompDef *d);   /* index of the model choice
                                                     parameter, or -1 */

/* ------------------------------------------------------------------ */
/* design data                                                        */
/* ------------------------------------------------------------------ */
typedef struct Comp {
    struct Comp   *next;
    const CompDef *def;
    char           name[NAMELEN];
    int            x, y;        /* grid units */
    int            rot, mir;    /* rot 0..3 (x90 deg cw), mirror x */
    char           val[MAXPARAMS][VALLEN];
    int            sel;
    int            disabled;    /* deactivated (ADS): 0 active, 1 removed
                                   from the simulation (pins open),
                                   2 removed and its pins shorted */
} Comp;

typedef struct Wire {
    struct Wire *next;
    int          x1, y1, x2, y2;
    int          sel;
} Wire;

typedef enum { PT_RECT, PT_SMITH, PT_POLAR, PT_TABLE } PlotType;

typedef struct { int trace, idx; } Marker;

struct MdiWin;

typedef struct Plot {
    struct Plot *next;
    char      name[NAMELEN];
    PlotType  type;
    char      dataset[NAMELEN];          /* "" = automatic        */
    int       ntrace;
    char      trace[MAXTRACE][EXPRLEN];
    int       autoscale;
    double    xmin, xmax, ymin, ymax;
    int       xlog;
    int       nmark;
    Marker    mark[MAXMARKER];
    int       msel;                       /* selected marker, -1 none  */
    int       mdrag;                      /* dragging it with the mouse*/
    double    swr;                        /* >1: SWR circle, Smith   */
    int       tablescroll;
    /* window geometry (saved) */
    int       gx, gy, gw, gh;
    /* runtime */
    struct MdiWin *win;
    Widget    canvas;
    Widget    typemenu;
    Pixmap    pix;
    int       pw, ph;
    int       px0, py0, px1, py1;        /* plot area (pixels)    */
    double    cx0, cx1, cy0, cy1;        /* current axis limits   */
    int       rb_active, rbx0, rby0, rbx1, rby1;
} Plot;

typedef struct Design {
    char     filename[1024];
    char     title[128];
    Comp    *comps;
    Wire    *wires;
    Plot    *plots;
    int      modified;
    int      page_gx, page_gy, page_gw, page_gh;
    int      ndatafile;                  /* DATAFILE lines read  */
    char     datafile[MAXDATAFILE][1024];/* from the design file */
} Design;

extern Design *D;

/* design.c */
void     design_new(void);
void     design_clear(void);
Comp    *comp_new(const CompDef *def, int x, int y);
void     comp_unique_name(Comp *c);
Comp    *comp_find(const char *name);
const char *comp_param(const Comp *c, const char *pname);
void     comp_set_param(Comp *c, const char *pname, const char *val);
const char *comp_model_type(const Comp *c);   /* int, s2p or spice */
int      param_visible(const CompDef *d, int i, const char *type);
void     comp_delete(Comp *c);
Wire    *wire_new(int x1, int y1, int x2, int y2);
void     wire_delete(Wire *w);
void     comp_pin_pos(const Comp *c, int pin, int *x, int *y);
void     xform_pt(int rot, int mir, double x, double y, double *ox, double *oy);
void     comp_bbox(const Comp *c, double bb[4]);
char    *design_serialize(int with_displays);
int      design_parse(const char *buf, int with_displays, char *err, int errlen);
int      design_save(const char *fname);
int      design_load(const char *fname);
void     undo_push(void);
void     undo_undo(void);
void     undo_redo(void);
void     undo_reset(void);
void     design_modified(void);
int      comp_active_sim(const Comp *c);    /* enabled controller */
Plot    *plot_new(void);
void     plot_free(Plot *d);
void     wires_cleanup(void);

/* ------------------------------------------------------------------ */
/* simulation data                                                    */
/* ------------------------------------------------------------------ */
typedef struct Dataset {
    struct Dataset *next;
    char    name[NAMELEN];   /* controller instance name             */
    char    plotname[64];
    char    analysis[16];    /* op, dc, ac, tran, sp                 */
    int     complex;
    int     nvars, npts;
    char  **vname;
    double **re, **im;       /* [var][pt]                            */
    int     imported;        /* loaded from a data file (Touchstone) */
    int     nports;          /* imported: number of ports            */
    double  z0;              /* imported: reference impedance        */
    char    source[1024];    /* imported: file path                  */
    /* Monte Carlo: the datasets of the random runs (NULL: failed run)
       and whether each run meets every GOAL (1, 0, -1 unknown) */
    int     nmc;
    struct Dataset **mc;
    signed char *mcpass;
    /* parameter sweep: run r has the value sweepval[r] of the VAR entry
       sweepvar and, with a second variable, sweepval2[r] of sweepvar2
       (else NULL); runs are every pair, the first variable changing
       fastest: run r = j * sweepn1 + i */
    int     sweep, sweepn1, sweepn2;
    char    sweepvar[NAMELEN], sweepvar2[NAMELEN];
    double *sweepval, *sweepval2;
} Dataset;

extern Dataset *datasets;

/* vfit.c: rational (vector) fit of Touchstone data for the time-domain
   model of S1P / S2P; poles in rad/s, real basis coefficients c (pairs:
   c[k] + j c[k+1] is the residue of the pole with Im > 0) */
#define VF_MAXN 100
#define VF_MAXP 2
typedef struct {
    int    nports, n;                       /* ports, poles              */
    int    kind[VF_MAXN];                   /* 0 real, 1/2 pair          */
    double pr[VF_MAXN], pi[VF_MAXN];
    double c[VF_MAXP * VF_MAXP][VF_MAXN];   /* element j*np+k = S_jk     */
    double d[VF_MAXP * VF_MAXP];
    double rms, maxerr;                     /* fit error on the data     */
    double smax;                            /* largest |S_jk| (>= 1)     */
    double sig_data, sig_fit;               /* largest singular values   */
    int    passive, enforce_iter;
    double scaled;                          /* 1: no scaling needed      */
} VFModel;
int vf_fit(const Dataset *ds, int order, VFModel *m, char *err, int errlen);

/* sim.c */
void     sim_env_init(void);           /* XMDS_DEBUG / XMDS_CORES / XMDS_THREADS */
void     sim_init(void);
void     sim_cleanup(void);
void     sim_run(void);
void     sim_stop(void);
int      sim_running(void);
int      sim_debug(void);              /* 1: keep the temporary files   */
void     sim_set_debug(int on);
int      sim_cores(void);              /* parallel ngspice runs, 0 = all */
void     sim_set_cores(int n);
int      sim_threads(void);            /* OpenMP threads of ngspice, 0 = default */
void     sim_set_threads(int n);
void     sim_clear_results(void);      /* simulated data only  */
void     sim_clear_all(void);          /* also imported files  */
void     dataset_append(Dataset *ds);
void     dataset_free(Dataset *ds);
void     dataset_remove(Dataset *ds);
Dataset *sim_raw_read(const char *fname, const char *dsname);
int      sim_run_batch(const char *dir, char *err, int errlen);

/* spicelib.c : .model / .subckt entries of a SPICE model file */
typedef struct {
    char name[64];
    char type[16];          /* model type (npn, d, nmos...) or "subckt" */
    int  nnodes;            /* subckt: number of nodes                 */
    char section[64];       /* .lib section holding it, "" = none      */
    char params[256];       /* subckt: parameter names, space separated */
} SpiceEntry;
int spicelib_scan(const char *path, SpiceEntry *out, int max,
                  char *err, int errlen);
int spicelib_compatible(const struct CompDef *d, const SpiceEntry *e);
int spicelib_pick(const struct CompDef *d, const SpiceEntry *e, int n,
                  const char *name, char *err, int errlen);

/* touchstone.c */
Dataset *touchstone_read(const char *fname, char *err, int errlen);
Dataset *data_import_touchstone(const char *fname, char *err, int errlen);
void     data_load_pending(void);
int      touchstone_dump(const char *fname);
enum { TS_MA, TS_DB, TS_RI };
int      touchstone_nports(const Dataset *ds);
int      touchstone_write(const Dataset *ds, const char *fname, int fmt,
                          int unit, char *err, int errlen);
int      touchstone_export_main(int argc, char **argv);
void     dlg_export_touchstone(void);
int      datafile_resolve(const char *fn, char *out, int outlen);
Dataset *dataset_find(const char *name);
int      dataset_var(const Dataset *ds, const char *name);
const char *sim_log(void);
const char *sim_tmpdir(void);
const char *sim_ngspice_path(void);
void     sim_set_ngspice_path(const char *p);

/* netlist.c */
typedef struct {
    int  x, y;
    char node[NAMELEN];
} NodeAnnot;

extern char netlist_warning[256];
char    *netlist_generate(const char *rawdir, char *err, int errlen);
void     netlist_spice_name(const Comp *c, char *out, int outlen);
extern NodeAnnot *node_annot;
extern int        nnode_annot;
void     netlist_connectivity(void);       /* fills node_annot */
int      netlist_point_info(int x, int y); /* connections at pt */
void     netlist_nets(void);               /* nets of D (artwork.c) */
int      netlist_pin_net(const Comp *c, int pin);
int      netlist_net_gnd(int net);
const char *netlist_net_name(int net);

/* expr.c */
typedef struct {
    int     n;
    double *re, *im;
    int     iscomplex;
    int     curve;      /* points of a curve in the reflection plane
                           (stability, gain circles), not one per point
                           of the sweep */
    int     hatch;      /* stability circle: unstable side, 1 = left of
                           the path (inside), -1 = right (outside) */
    int     chartstab;  /* stability circle outside the chart: 1 the
                           whole chart is stable, -1 unstable */
} CVec;

int      expr_eval(const char *s, const Dataset *ds, CVec *out,
                   char *err, int errlen);
void     cvec_free(CVec *v);

/* units.c */
int      parse_value(const char *s, double *out);
void     fmt_eng(double v, const char *unit, char *buf, int buflen);
void     fmt_num(double v, char *buf, int buflen);
char    *xstrdup(const char *s);
void     strlcpy0(char *dst, const char *src, int n);
void     microstrip_analyze(double w, double h, double er,
                            double *z0, double *eeff);
double   microstrip_synth(double z0, double h, double er);
void     ms_step(double w1, double w2, double h, double er,
                 double *l1, double *l2, double *c);
typedef struct {
    double dout, davg, len;     /* outer / mean diameter, trace length */
    double lfree, gfactor, l;   /* free-space L, ground factor, L      */
    double rdc, kcrowd, kskin;  /* R(f) = rdc*sqrt(1+kcrowd^2*kskin*f) */
    double cg;                  /* trace capacitance to ground         */
} SpiralResult;
int      spiral_calc(const char *shape, double n, double di, double w,
                     double s, double t, double sigma, double h, double er,
                     double hg, SpiralResult *r);
double   pad_cap(double w, double l, double h, double er);
void     mcoupled_analyze(double w, double s, double h, double er,
                          double *zle, double *zlo, double *eee, double *eeo);
void     ms_corner(double w, double h, double er, double *l, double *c);
void     ms_mbend(double w, double h, double er, double *l, double *c);
double   ms_open_cap(double w, double h, double er);
void     ms_gap(double w1, double w2, double s, double h, double er,
                double *c1, double *c2, double *cs);
void     ms_tee(double w1, double w2, double w3, double h, double er,
                double *la, double *lb, double *ls, double *c);

/* ------------------------------------------------------------------ */
/* GUI                                                                */
/* ------------------------------------------------------------------ */
typedef struct MdiWin {
    Widget  frame, titlebar, title, bmin, bmax, bclose, work;
    Widget  icon;
    int     maximized;
    Position sx, sy;
    Dimension sw, sh;
    int     drag_mode, drag_rx, drag_ry;
    Position drag_x, drag_y;
    Dimension drag_w, drag_h;
    void  (*close_cb)(struct MdiWin *, void *);
    void   *data;
    char    name[128];
} MdiWin;

/* mdi.c */
MdiWin *mdi_create(const char *title, int x, int y, int w, int h,
                   void (*close_cb)(MdiWin *, void *), void *data);
void    mdi_set_title(MdiWin *m, const char *title);
void    mdi_raise(MdiWin *m);
void    mdi_show(MdiWin *m);
void    mdi_destroy(MdiWin *m);
void    mdi_geometry(MdiWin *m, int *x, int *y, int *w, int *h);

/* main.c */
extern XtAppContext app;
extern Widget       toplevel, desktop, statusw, coordw;
extern Colormap     cmap;
unsigned long  color(const char *name);
XFontStruct   *font_get(int px);
XFontStruct   *ui_font(void);
void           status(const char *fmt, ...);
void           prompt(const char *fmt, ...);
void           set_coords(const char *s);
void           busy_cursor(int on);
void           desktop_refresh_icons(void);
void           update_title(void);
void           popup_menu_at_widget(Widget menu, Widget w);
void           app_quit(void);
void           file_new(void);
void           file_open(void);
void           file_save(void);
void           file_save_as(void);
void           file_export_netlist(void);
void           open_design_file(const char *fn);
void           palette_select(int idx);

/* symbol.c */
void   symbol_draw(Drawable dr, GC gc, const char *sym,
                   double ox, double oy, double scale, int rot, int mir,
                   int fontpx);
void   symbol_extent(const char *sym, double bb[4]);
Pixmap symbol_icon(const CompDef *d, int w, int h,
                   unsigned long fg, unsigned long bg);

/* schem.c */
typedef enum {
    M_SELECT, M_INSERT, M_WIRE, M_DRAGMOVE, M_ATTACH, M_PAN, M_BOX,
    M_PICK_DELETE, M_PICK_MOVE, M_PICK_COPY, M_PICK_ROTATE, M_PICK_EDIT,
    M_PICK_TOGGLE, M_PICK_SHORT
} SchMode;

void   schem_open(void);
void   schem_redraw(void);
void   schem_set_mode(SchMode m);
void   schem_insert(const CompDef *def);
void   schem_cmd_move(void);
void   schem_cmd_copy(void);
void   schem_cmd_delete(void);
void   schem_cmd_rotate(void);
void   schem_cmd_mirror(void);
void   schem_cmd_edit(void);
void   schem_cmd_wire(void);
void   schem_zoom(double f);
void   schem_fit(void);
void   schem_select_all(int on);
void   schem_select_kind(int comps, int wires);
void   schem_toggle_grid(void);
void   schem_set_annotate(int on);
int    schem_get_annotate(void);
void   schem_set_showparams(int on);
void   schem_set_shownodes(int on);
void   schem_cmd_toggle(void);
void   schem_cmd_short(void);
int    schem_get_showparams(void);
void   schem_close(void);
void   schem_update_title(void);
MdiWin *schem_win(void);

/* plot.c */
void   plot_open(Plot *d);
void   plot_redraw(Plot *d);
void   plots_redraw_all(void);
void   plots_update_titles(void);
void   plot_close(Plot *d);
void   plot_create_new(void);
void   plot_create_for_dataset(const Dataset *ds);
void   plot_export_csv(Plot *d, const char *fname);
Plot  *plot_current(void);

/* dialogs.c */
void   dlg_edit_comp(Comp *c);
void   dlg_traces(Plot *d);
void   dlg_axes(Plot *d);
void   dlg_linecalc(void);
void   dlg_part_list(void);
void   dlg_import_touchstone(void);
void   dlg_remove_datafile(void);
void   dlg_message(const char *title, const char *msg);
void   dlg_error(const char *msg);
int    dlg_question(const char *msg);
void   dlg_prompt(const char *title, const char *label, const char *init,
                  void (*cb)(const char *, void *), void *data);
void   textwin_show(const char *which, const char *title, const char *text);
void   dlg_keys_help(void);
void   dlg_about(void);
void   dlg_file_initial(const char *path);
void   dlg_file(const char *title, const char *pattern, int save,
                void (*cb)(const char *, void *), void *data);

/* ------------------------------------------------------------------ */
/* hierarchy (hier.c)                                                 */
/* ------------------------------------------------------------------ */
#define MAXOVR 24
typedef struct {
    int    n;
    char   name[MAXOVR][NAMELEN];
    double v[MAXOVR];
} PVarList;

void           hier_scope_clear(void);
void           hier_scope_set(const char *name, double v);
int            hier_scope_get(const char *name, double *v);
int            hier_scope_count(void);
void           hier_scope_item(int i, const char **name, double *v);
int            hier_eval(const char *s, double *out);
int            hier_split_assign(const char *s, char *name, int nlen,
                                 char *val, int vlen);
int            netlist_sub_overrides(const Comp *c, PVarList *o, char *err,
                                     int errlen);
int            hier_scope_from_design(const PVarList *ovr, char *bad,
                                      int badlen);
int            hier_resolve_path(const char *fn, const char *base,
                                 char *out, int outlen);
const CompDef *hier_def_for(const char *fn, const char *base, char *path,
                            int pathlen);
const char    *hier_def_problem(const CompDef *d);
int            hier_is_sub(const Comp *c);
void           hier_resolve(Comp *c);
void           hier_resolve_all(void);
void           hier_nav_push(const char *parent);
const char    *hier_nav_pop(void);
void           hier_nav_reset(void);
int            hier_nav_depth(void);
void           hier_push_into(Comp *c);
void           hier_pop(void);
void           schem_cmd_push(void);
void           design_free_lists(void);

/* ------------------------------------------------------------------ */
/* optimization with ASCO (optim.c)                                   */
/* ------------------------------------------------------------------ */
#define MAXGOAL    32
typedef struct {
    char   name[NAMELEN];
    char   expr[VALLEN];
    char   ds[NAMELEN];
    int    op;                  /* '<' '>' '=' */
    double val, x0, x1, w;
    int    has0, has1;
} OptGoal;
int            optim_page_goals(OptGoal *g, int max);
int            optim_goal_eval(const OptGoal *g, const Dataset *ds,
                               double *cost, double *worst, char *err,
                               int errlen);
int            optim_eval_main(int argc, char **argv);
void           optim_start(void);
void           optim_stop(void);
int            optim_running(void);
void           optim_cleanup(void);
const char    *optim_asco_path(void);
void           optim_set_asco_path(const char *p);

/* ------------------------------------------------------------------ */
/* Monte Carlo analysis (monte.c)                                     */
/* ------------------------------------------------------------------ */
int            monte_main(int argc, char **argv);
void           monte_start(void);
void           sweep_start(void);              /* parameter sweep */
void           monte_stop(void);
int            monte_running(void);
void           monte_cleanup(void);
const char    *monte_report(void);
void           monte_set_report(const char *s);

/* ------------------------------------------------------------------ */
/* results kept next to the design (results.c)                        */
/* ------------------------------------------------------------------ */
void           results_mark(void);
void           results_save(void);
int            results_load(void);
void           results_forget(void);

/* ------------------------------------------------------------------ */
/* artwork: layout of the microstrip circuit, DXF export (artwork.c)  */
/* ------------------------------------------------------------------ */
typedef struct Artwork Artwork;
Artwork       *artwork_build(char *err, int errlen);
void           artwork_free(Artwork *a);
const char    *artwork_report(const Artwork *a);
int            artwork_nwarn(const Artwork *a);
int            artwork_write_dxf(const Artwork *a, const char *fname,
                                 const char *unit, int names, char *err,
                                 int errlen);
int            artwork_main(int argc, char **argv);
void           artwork_open(void);
void           artwork_close(void);
void           artwork_refresh(void);
void           artwork_export_dialog(void);

#endif
