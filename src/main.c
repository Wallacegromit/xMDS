/*
 * xMDS - main.c : application shell, MDS command bar, Menu and
 *                 Components panels, desktop and status line.
 *
 * A remake of the HP 85150B Microwave Design System look & feel,
 * using only Xlib, Xt and Motif.  Simulation engine: ngspice.
 */
#include <stdlib.h>
#include <locale.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <signal.h>
#include <unistd.h>
#include <dirent.h>
#include <X11/cursorfont.h>
#include <X11/Xatom.h>
#include <Xm/Xm.h>
#include <Xm/Form.h>
#include <Xm/RowColumn.h>
#include <Xm/PushB.h>
#include <Xm/PushBG.h>
#include <Xm/ToggleBG.h>
#include <Xm/SeparatoG.h>
#include <Xm/Label.h>
#include <Xm/LabelG.h>
#include <Xm/Frame.h>
#include <Xm/DrawingA.h>
#include <Xm/TextF.h>
#include <Xm/ScrolledW.h>
#include <Xm/Protocols.h>
#include <Xm/MenuShell.h>
#include "xmds.h"

XtAppContext app;
Widget toplevel, desktop, statusw, coordw;
Colormap cmap;

static Widget palette_rc, palette_option, mainform, leftpanel;
static Widget *dicons;
static int ndicons;
static int cur_palette;
static Widget tg_grid, tg_params, tg_annot;

static String fallback[] = {
    "*fontList: -misc-fixed-bold-r-normal--13-*-*-*-*-70-iso8859-1",
    "*background: #c6c6de",
    "*foreground: black",
    "*highlightThickness: 0",
    "*desktop.background: #55555e",
    "*XmTextField.background: #eeeeff",
    "*XmText.background: #eeeeff",
    "*XmList.background: #eeeeff",
    "*mdiTitleBar.background: #a9a9d4",
    "*mdiTitle.background: #a9a9d4",
    "*mdiButton.background: #a9a9d4",
    "*canvas.background: white",
    "*plotCanvas.background: white",
    "*artCanvas.background: white",
    "*statusLine.background: #c6c6de",
    "*mdiIcon.background: #b4b4d8",
    "*desktopIcon.background: #55555e",
    "*cmdButton.marginWidth: 4",
    "*cmdButton.marginHeight: 1",
    "*cmdButton.shadowThickness: 2",
    "*menuButton.shadowThickness: 2",
    "*stripButton.marginWidth: 1",
    "*stripButton.marginHeight: 0",
    "*stripButton.shadowThickness: 2",
    "*stripButton.fontList: -misc-fixed-bold-r-normal--13-*-*-*-*-70-iso8859-1",
    "*plotButton.marginHeight: 0",
    NULL
};

/* ------------------------------------------------------------------ */
/* colours, fonts, messages                                           */
/* ------------------------------------------------------------------ */
unsigned long color(const char *name)
{
    static struct { char name[32]; unsigned long px; } cache[64];
    static int n;
    XColor c, e;
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(cache[i].name, name)) return cache[i].px;
    if (!XAllocNamedColor(XtDisplay(toplevel), cmap, name, &c, &e))
        c.pixel = BlackPixelOfScreen(XtScreen(toplevel));
    if (n < 64) {
        strlcpy0(cache[n].name, name, 32);
        cache[n++].px = c.pixel;
    }
    return c.pixel;
}

XFontStruct *font_get(int px)
{
    static const int sizes[] = { 6, 7, 8, 9, 10, 12, 13, 14, 15, 16, 18, 20, 24 };
    static XFontStruct *fonts[13];
    static XFontStruct *fallbackfs;
    int i, best = 0;
    for (i = 0; i < 13; i++)
        if (abs(sizes[i] - px) < abs(sizes[best] - px)) best = i;
    if (!fonts[best]) {
        char name[128];
        snprintf(name, sizeof name,
                 "-misc-fixed-medium-r-*--%d-*-*-*-*-*-iso8859-1", sizes[best]);
        fonts[best] = XLoadQueryFont(XtDisplay(toplevel), name);
        if (!fonts[best]) {
            if (!fallbackfs) fallbackfs = XLoadQueryFont(XtDisplay(toplevel), "fixed");
            fonts[best] = fallbackfs;
        }
    }
    return fonts[best];
}

XFontStruct *ui_font(void)
{
    static XFontStruct *fs;
    if (!fs) {
        fs = XLoadQueryFont(XtDisplay(toplevel),
                            "-misc-fixed-bold-r-normal--13-*-*-*-*-70-iso8859-1");
        if (!fs) fs = font_get(13);
    }
    return fs;
}

void status(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (statusw) XmTextFieldSetString(statusw, buf);
}

void prompt(const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (statusw) XmTextFieldSetString(statusw, buf);
}

void set_coords(const char *s)
{
    XmString xs;
    if (!coordw) return;
    xs = XmStringCreateLocalized((char *)s);
    XtVaSetValues(coordw, XmNlabelString, xs, NULL);
    XmStringFree(xs);
}

void busy_cursor(int on)
{
    static Cursor watch;
    Display *dpy = XtDisplay(toplevel);
    if (!watch) watch = XCreateFontCursor(dpy, XC_watch);
    if (on) XDefineCursor(dpy, XtWindow(toplevel), watch);
    else XUndefineCursor(dpy, XtWindow(toplevel));
    XFlush(dpy);
}

void update_title(void)
{
    char buf[1200];
    const char *fn = D->filename[0] ? D->filename : "untitled";
    const char *b = strrchr(fn, '/');
    snprintf(buf, sizeof buf, "xMDS - %s%s%s", b ? b + 1 : fn,
             hier_nav_depth() ? " (sub-design, u = up)" : "",
             D->modified ? " [modified]" : "");
    XtVaSetValues(toplevel, XmNtitle, buf, NULL);
    schem_update_title();
    plots_update_titles();
}

/* post a popup menu just below a widget */
void popup_menu_at_widget(Widget menu, Widget w)
{
    XButtonPressedEvent ev;
    Position rx, ry;
    Dimension h;
    XtVaGetValues(w, XmNheight, &h, NULL);
    XtTranslateCoords(w, 0, (Position)h, &rx, &ry);
    memset(&ev, 0, sizeof ev);
    ev.type = ButtonPress;
    ev.display = XtDisplay(w);
    ev.window = XtWindow(w);
    ev.root = RootWindowOfScreen(XtScreen(w));
    ev.x_root = rx;
    ev.y_root = ry;
    ev.button = 1;
    ev.time = XtLastTimestampProcessed(XtDisplay(w));
    XmMenuPosition(menu, &ev);
    XtManageChild(menu);
}

/* ------------------------------------------------------------------ */
/* menu helpers                                                       */
/* ------------------------------------------------------------------ */
static Widget menu_item(Widget menu, const char *label, const char *acc,
                        XtCallbackProc cb, XtPointer data)
{
    Widget w;
    XmString as = acc ? XmStringCreateLocalized((char *)acc) : NULL;
    w = XtVaCreateManagedWidget("menuItem", xmPushButtonGadgetClass, menu,
                                XtVaTypedArg, XmNlabelString, XmRString,
                                label, (int)strlen(label) + 1,
                                as ? XmNacceleratorText : NULL, as, NULL);
    if (as) XmStringFree(as);
    if (cb) XtAddCallback(w, XmNactivateCallback, cb, data);
    return w;
}

static Widget menu_toggle(Widget menu, const char *label, int set,
                          XtCallbackProc cb, XtPointer data)
{
    Widget w = XtVaCreateManagedWidget("menuToggle", xmToggleButtonGadgetClass,
                                       menu, XmNset, set ? XmSET : XmUNSET,
                                       XmNvisibleWhenOff, True,
                                       XtVaTypedArg, XmNlabelString, XmRString,
                                       label, (int)strlen(label) + 1, NULL);
    XtAddCallback(w, XmNvalueChangedCallback, cb, data);
    return w;
}

static void menu_sep(Widget menu)
{
    XtVaCreateManagedWidget("sep", xmSeparatorGadgetClass, menu, NULL);
}

static void post_cb(Widget w, XtPointer cd, XtPointer cb)
{
    (void)cb;
    popup_menu_at_widget((Widget)cd, w);
}

static Widget cmd_button(Widget parent, const char *label, const char *name)
{
    return XtVaCreateManagedWidget(name, xmPushButtonWidgetClass, parent,
                                   XtVaTypedArg, XmNlabelString, XmRString,
                                   label, (int)strlen(label) + 1, NULL);
}

static Widget cmd_menu(Widget bar, const char *label)
{
    Widget b = cmd_button(bar, label, "cmdButton");
    Widget m = XmCreatePopupMenu(b, "cmdMenu", NULL, 0);
    XtVaSetValues(m, XmNpopupEnabled, XmPOPUP_DISABLED, NULL);
    XtAddCallback(b, XmNactivateCallback, post_cb, m);
    return m;
}

/* ------------------------------------------------------------------ */
/* callbacks                                                          */
/* ------------------------------------------------------------------ */
static void cb_action(Widget w, XtPointer cd, XtPointer cb)
{
    const char *a = cd;
    (void)w; (void)cb;
    if (!strcmp(a, "page")) schem_open();
    else if (!strcmp(a, "newdisp")) plot_create_new();
    else if (!strcmp(a, "log")) textwin_show("log", "SIMULATION LOG", sim_log());
    else if (!strcmp(a, "netlist") || !strcmp(a, "gennet")) {
        char err[256];
        char *n = netlist_generate(sim_tmpdir(), err, sizeof err);
        textwin_show("netlist", "NETLIST", n);
        if (err[0]) status("netlist: %s", err);
        free(n);
    } else if (!strcmp(a, "closedisp")) {
        Plot *p, *nx;
        for (p = D->plots; p; p = nx) {
            nx = p->next;
            if (p->win) plot_close(p);
        }
    } else if (!strcmp(a, "redraw")) { schem_redraw(); plots_redraw_all(); }
    else if (!strcmp(a, "sim")) sim_run();
    else if (!strcmp(a, "push")) schem_cmd_push();
    else if (!strcmp(a, "toggle")) schem_cmd_toggle();
    else if (!strcmp(a, "short")) schem_cmd_short();
    else if (!strcmp(a, "pop")) hier_pop();
    else if (!strcmp(a, "stop")) sim_stop();
    else if (!strcmp(a, "optim")) optim_start();
    else if (!strcmp(a, "optstop")) optim_stop();
    else if (!strcmp(a, "monte")) monte_start();
    else if (!strcmp(a, "montestop")) monte_stop();
    else if (!strcmp(a, "sweep")) sweep_start();
    else if (!strcmp(a, "montelog"))
        textwin_show("mc", !strncmp(monte_report(), "PARAMETER", 9) ?
                     "PARAMETER SWEEP" : "MONTE CARLO",
                     *monte_report() ? monte_report()
                     : "No Monte Carlo analysis or parameter sweep yet: "
                       "PERFORM > Monte Carlo (F7) or Parameter Sweep (F8).");
    else if (!strcmp(a, "optlog")) {
        extern const char *optim_log(void);
        textwin_show("optlog", "OPTIMIZER LOG", optim_log());
    }
    else if (!strcmp(a, "clear")) {
        sim_clear_results();
        results_forget();
        schem_set_annotate(-1);
        plots_redraw_all();
        schem_redraw();
        status("results cleared");
    } else if (!strcmp(a, "fit")) schem_fit();
    else if (!strcmp(a, "selall")) schem_select_all(1);
    else if (!strcmp(a, "selnone")) schem_select_all(0);
    else if (!strcmp(a, "selcomp")) schem_select_kind(1, 0);
    else if (!strcmp(a, "selwire")) schem_select_kind(0, 1);
    else if (!strcmp(a, "inspart")) dlg_part_list();
    else if (!strcmp(a, "inswire")) schem_cmd_wire();
    else if (!strcmp(a, "insgnd")) schem_insert(complib_find("GND"));
    else if (!strcmp(a, "insport")) schem_insert(complib_find("PORT"));
    else if (!strcmp(a, "insname")) schem_insert(complib_find("NAME"));
    else if (!strcmp(a, "instext")) schem_insert(complib_find("TEXT"));
    else if (!strcmp(a, "move")) schem_cmd_move();
    else if (!strcmp(a, "copy")) schem_cmd_copy();
    else if (!strcmp(a, "delete")) schem_cmd_delete();
    else if (!strcmp(a, "undo")) undo_undo();
    else if (!strcmp(a, "redo")) undo_redo();
    else if (!strcmp(a, "linecalc")) dlg_linecalc();
    else if (!strcmp(a, "import")) dlg_import_touchstone();
    else if (!strcmp(a, "tsexport")) dlg_export_touchstone();
    else if (!strcmp(a, "rmdata")) dlg_remove_datafile();
    else if (!strcmp(a, "keys")) dlg_keys_help();
    else if (!strcmp(a, "about")) dlg_about();
    else if (!strcmp(a, "new")) file_new();
    else if (!strcmp(a, "open")) file_open();
    else if (!strcmp(a, "save")) file_save();
    else if (!strcmp(a, "saveas")) file_save_as();
    else if (!strcmp(a, "export")) file_export_netlist();
    else if (!strcmp(a, "quit")) app_quit();
    else if (!strcmp(a, "layout")) artwork_open();
    else if (!strcmp(a, "dxf")) artwork_export_dialog();
    else if (!strcmp(a, "csv")) {
        Plot *p = plot_current();
        if (!p) dlg_error("open (click into) a display first");
        else {
            extern void plot_csv_dialog(Plot *);
            plot_csv_dialog(p);
        }
    }
}

static void path_set(const char *s, void *d)
{
    (void)d;
    sim_set_ngspice_path(s);
    status("ngspice: %s", sim_ngspice_path());
}

static void asco_set(const char *s, void *d)
{
    (void)d;
    optim_set_asco_path(s);
    status("ASCO: %s", optim_asco_path());
}

static void title_set(const char *s, void *d)
{
    (void)d;
    strlcpy0(D->title, s, sizeof D->title);
    design_modified();
}

static void cb_set(Widget w, XtPointer cd, XtPointer cb)
{
    const char *a = cd;
    int on = XmToggleButtonGadgetGetState(w);
    (void)cb;
    if (!strcmp(a, "grid")) schem_toggle_grid();
    else if (!strcmp(a, "params")) schem_set_showparams(on);
    else if (!strcmp(a, "annot")) schem_set_annotate(on);
    else if (!strcmp(a, "nodes")) schem_set_shownodes(on);
    else if (!strcmp(a, "debug")) {
        sim_set_debug(on);
        if (on)
            status("debug mode on: temporary files kept in %s",
                   sim_tmpdir());
        else
            status("debug mode off: temporary files are removed again");
    }
}

static void cores_set(const char *s, void *d)
{
    int n = atoi(s ? s : "");
    (void)d;
    sim_set_cores(n);
    if (n > 0)
        status("ngspice: %d parallel run(s) (Monte Carlo, sweep)", n);
    else
        status("ngspice: parallel runs = number of processors");
}

static void threads_set(const char *s, void *d)
{
    int n = atoi(s ? s : "");
    (void)d;
    sim_set_threads(n);
    if (n > 0)
        status("ngspice: %d OpenMP thread(s) per run", n);
    else
        status("ngspice: OpenMP threads = ngspice's own default");
}

static void cb_prompt(Widget w, XtPointer cd, XtPointer cb)
{
    static char num[32];
    (void)w; (void)cb;
    if (!strcmp(cd, "asco"))
        dlg_prompt("ASCO", "ASCO optimizer executable:", optim_asco_path(),
                   asco_set, NULL);
    else if (!strcmp(cd, "path"))
        dlg_prompt("NGSPICE", "ngspice executable:", sim_ngspice_path(),
                   path_set, NULL);
    else if (!strcmp(cd, "cores")) {
        if (sim_cores() > 0) snprintf(num, sizeof num, "%d", sim_cores());
        else num[0] = 0;
        dlg_prompt("NGSPICE CORES",
                   "parallel ngspice runs, Monte Carlo and sweep "
                   "(blank = number of processors):", num, cores_set, NULL);
    } else if (!strcmp(cd, "threads")) {
        if (sim_threads() > 0) snprintf(num, sizeof num, "%d", sim_threads());
        else num[0] = 0;
        dlg_prompt("NGSPICE THREADS",
                   "OpenMP threads of one ngspice run "
                   "(blank = ngspice's default):", num, threads_set, NULL);
    } else
        dlg_prompt("TITLE", "Design title:", D->title, title_set, NULL);
}

static void build_cmdbar(Widget parent, Widget *barp)
{
    Widget bar, m, b;
    bar = XtVaCreateManagedWidget("cmdBar", xmRowColumnWidgetClass, parent,
                                  XmNorientation, XmHORIZONTAL,
                                  XmNspacing, 2, XmNmarginHeight, 3,
                                  XmNmarginWidth, 3,
                                  XmNtopAttachment, XmATTACH_FORM,
                                  XmNleftAttachment, XmATTACH_FORM,
                                  XmNrightAttachment, XmATTACH_FORM, NULL);
    *barp = bar;

    m = cmd_menu(bar, "WINDOW");
    menu_item(m, "Circuit Page", NULL, cb_action, "page");
    menu_item(m, "New Display", NULL, cb_action, "newdisp");
    menu_item(m, "Simulation Log", NULL, cb_action, "log");
    menu_item(m, "Netlist", NULL, cb_action, "netlist");
    menu_item(m, "Artwork", NULL, cb_action, "layout");
    menu_item(m, "Optimizer Log", NULL, cb_action, "optlog");
    menu_item(m, "Monte Carlo / Sweep Report", NULL, cb_action, "montelog");
    menu_sep(m);
    menu_item(m, "Close All Displays", NULL, cb_action, "closedisp");
    menu_item(m, "Redraw All", NULL, cb_action, "redraw");
    menu_sep(m);
    menu_item(m, "Push Into Sub-Design", "h", cb_action, "push");
    menu_item(m, "Up to Parent Design", "u", cb_action, "pop");

    m = cmd_menu(bar, "PERFORM");
    menu_item(m, "Simulate", "F5", cb_action, "sim");
    menu_item(m, "Stop Simulation", NULL, cb_action, "stop");
    menu_item(m, "Optimize", "F6", cb_action, "optim");
    menu_item(m, "Stop Optimization", NULL, cb_action, "optstop");
    menu_item(m, "Monte Carlo", "F7", cb_action, "monte");
    menu_item(m, "Stop Monte Carlo", NULL, cb_action, "montestop");
    menu_item(m, "Parameter Sweep", "F8", cb_action, "sweep");
    menu_item(m, "Stop Parameter Sweep", NULL, cb_action, "montestop");
    menu_item(m, "Activate/Deactivate", "x", cb_action, "toggle");
    menu_item(m, "Deactivate and Short", "X", cb_action, "short");
    menu_item(m, "Generate Netlist", NULL, cb_action, "gennet");
    menu_item(m, "Clear Results", NULL, cb_action, "clear");
    menu_sep(m);
    menu_item(m, "Fit Page", "f", cb_action, "fit");

    m = cmd_menu(bar, "SET");
    tg_grid = menu_toggle(m, "Grid", 1, cb_set, "grid");
    tg_params = menu_toggle(m, "Show Parameters", 1, cb_set, "params");
    tg_annot = menu_toggle(m, "Annotate DC Voltages", 1, cb_set, "annot");
    menu_toggle(m, "Show Node Names", 0, cb_set, "nodes");
    menu_toggle(m, "Debug Mode (keep temp files)", sim_debug(), cb_set,
                "debug");
    menu_sep(m);
    menu_item(m, "Design Title...", NULL, cb_prompt, "title");
    menu_item(m, "ngspice Path...", NULL, cb_prompt, "path");
    menu_item(m, "ngspice Cores...", NULL, cb_prompt, "cores");
    menu_item(m, "ngspice Threads...", NULL, cb_prompt, "threads");
    menu_item(m, "ASCO Path...", NULL, cb_prompt, "asco");

    m = cmd_menu(bar, "SELECT");
    menu_item(m, "All", "Ctrl+A", cb_action, "selall");
    menu_item(m, "None", "Esc", cb_action, "selnone");
    menu_item(m, "Components", NULL, cb_action, "selcomp");
    menu_item(m, "Wires", NULL, cb_action, "selwire");

    m = cmd_menu(bar, "INSERT");
    menu_item(m, "Component...", "i", cb_action, "inspart");
    menu_item(m, "Wire", "w", cb_action, "inswire");
    menu_item(m, "Ground", "g", cb_action, "insgnd");
    menu_item(m, "Port", "p", cb_action, "insport");
    menu_item(m, "Net Name", "n", cb_action, "insname");
    menu_item(m, "Text", "t", cb_action, "instext");
    menu_sep(m);
    menu_item(m, "Display", NULL, cb_action, "newdisp");

    b = cmd_button(bar, "MOVE", "cmdButton");
    XtAddCallback(b, XmNactivateCallback, cb_action, "move");
    b = cmd_button(bar, "COPY", "cmdButton");
    XtAddCallback(b, XmNactivateCallback, cb_action, "copy");
    b = cmd_button(bar, "DELETE", "cmdButton");
    XtAddCallback(b, XmNactivateCallback, cb_action, "delete");

    m = cmd_menu(bar, "UNDO");
    menu_item(m, "Undo", "Ctrl+Z", cb_action, "undo");
    menu_item(m, "Redo", "Ctrl+Y", cb_action, "redo");

    m = cmd_menu(bar, "TOOLS");
    menu_item(m, "Microstrip Calculator...", NULL, cb_action, "linecalc");
    menu_item(m, "Export Display Data (CSV)...", NULL, cb_action, "csv");
    menu_item(m, "Export Netlist...", NULL, cb_action, "export");
    menu_item(m, "Export Artwork (DXF)...", NULL, cb_action, "dxf");
    menu_sep(m);
    menu_item(m, "Import Touchstone (.sNp)...", NULL, cb_action, "import");
    menu_item(m, "Export Touchstone (.sNp)...", NULL, cb_action, "tsexport");
    menu_item(m, "Remove Data File...", NULL, cb_action, "rmdata");

    m = cmd_menu(bar, "HELP");
    menu_item(m, "Keys and Mouse", NULL, cb_action, "keys");
    menu_item(m, "About xMDS", NULL, cb_action, "about");
}

/* ------------------------------------------------------------------ */
/* left panel : Menu + Components                                     */
/* ------------------------------------------------------------------ */
static void hover_event(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)w; (void)cont;
    if (ev->type == EnterNotify) {
        const CompDef *d = cd;
        status("%s : %s", d->name, d->descr);
    }
}

static void palette_cb(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cb;
    schem_insert((const CompDef *)cd);
}

static void build_palette(void)
{
    WidgetList kids;
    Cardinal nk, i;
    int n = 0;
    unsigned long fg = BlackPixelOfScreen(XtScreen(toplevel));
    unsigned long bg = color("#e4e4f4");

    XtVaGetValues(palette_rc, XmNchildren, &kids, XmNnumChildren, &nk, NULL);
    for (i = 0; i < nk; i++) XtDestroyWidget(kids[i]);
    for (i = 0; i < (Cardinal)ncomplib; i++)
        if (!strcmp(complib[i].palette, palettes[cur_palette])) n++;
    XtVaSetValues(palette_rc, XmNnumColumns, (short)((n + 1) / 2), NULL);
    for (i = 0; i < (Cardinal)ncomplib; i++) {
        Widget b;
        Pixmap pm;
        if (strcmp(complib[i].palette, palettes[cur_palette])) continue;
        pm = symbol_icon(&complib[i], 44, 34,
                         complib[i].parasitic ? color("#909090") : fg, bg);
        b = XtVaCreateManagedWidget(complib[i].name, xmPushButtonWidgetClass,
                                    palette_rc,
                                    XmNlabelType, XmPIXMAP,
                                    XmNlabelPixmap, pm,
                                    XmNmarginWidth, 1, XmNmarginHeight, 1,
                                    XmNshadowThickness, 2, NULL);
        XtAddCallback(b, XmNactivateCallback, palette_cb, &complib[i]);
        XtAddEventHandler(b, EnterWindowMask, False, hover_event, &complib[i]);
    }
}

void palette_select(int idx)
{
    if (idx < 0 || idx >= npalettes) return;
    cur_palette = idx;
    build_palette();
}

static void palette_opt_cb(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cb;
    palette_select((int)(long)cd);
}

static void done_cb(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cd; (void)cb;
    schem_set_mode(M_SELECT);
}

static Widget filemenu;

static void file_cb(Widget w, XtPointer cd, XtPointer cb)
{
    (void)cd; (void)cb;
    popup_menu_at_widget(filemenu, w);
}

static Widget titled_frame(Widget parent, const char *title)
{
    Widget fr = XtVaCreateManagedWidget("panelFrame", xmFrameWidgetClass,
                                        parent, XmNshadowType, XmSHADOW_ETCHED_IN,
                                        XmNmarginWidth, 3, XmNmarginHeight, 3,
                                        NULL);
    XtVaCreateManagedWidget("frameTitle", xmLabelGadgetClass, fr,
                            XmNchildType, XmFRAME_TITLE_CHILD,
                            XtVaTypedArg, XmNlabelString, XmRString,
                            title, (int)strlen(title) + 1, NULL);
    return fr;
}

static void build_leftpanel(Widget parent, Widget top, Widget bottom)
{
    Widget fr, rc, b, form, pulldown, more;
    static const char *mnames[] = { "Design", "Layout", "Presentation",
                                    "Document", "Workbench", "File" };
    static const char *macts[] = { "page", "layout", "newdisp", "netlist",
                                   "linecalc", NULL };
    int i;
    Arg args[4];

    leftpanel = XtVaCreateManagedWidget("leftPanel", xmFormWidgetClass, parent,
                                        XmNtopAttachment, XmATTACH_WIDGET,
                                        XmNtopWidget, top,
                                        XmNleftAttachment, XmATTACH_FORM,
                                        XmNbottomAttachment, XmATTACH_WIDGET,
                                        XmNbottomWidget, bottom,
                                        XmNwidth, 156,
                                        XmNshadowThickness, 2,
                                        XmNshadowType, XmSHADOW_OUT,
                                        XmNmarginWidth, 3, XmNmarginHeight, 3,
                                        NULL);
    fr = titled_frame(leftpanel, "Menu");
    XtVaSetValues(fr, XmNtopAttachment, XmATTACH_FORM,
                  XmNleftAttachment, XmATTACH_FORM,
                  XmNrightAttachment, XmATTACH_FORM, NULL);
    rc = XtVaCreateManagedWidget("menuRC", xmRowColumnWidgetClass, fr,
                                 XmNorientation, XmVERTICAL,
                                 XmNpacking, XmPACK_COLUMN,
                                 XmNspacing, 3, NULL);
    for (i = 0; i < 6; i++) {
        b = cmd_button(rc, mnames[i], "menuButton");
        if (i == 4)   /* gap like the original between Document/Workbench */
            XtVaSetValues(b, NULL);
        if (macts[i]) XtAddCallback(b, XmNactivateCallback, cb_action,
                                    (XtPointer)macts[i]);
        else XtAddCallback(b, XmNactivateCallback, file_cb, NULL);
    }
    filemenu = XmCreatePopupMenu(b, "fileMenu", NULL, 0);
    XtVaSetValues(filemenu, XmNpopupEnabled, XmPOPUP_DISABLED, NULL);
    menu_item(filemenu, "New", "Ctrl+N", cb_action, "new");
    menu_item(filemenu, "Open...", "Ctrl+O", cb_action, "open");
    menu_item(filemenu, "Save", "Ctrl+S", cb_action, "save");
    menu_item(filemenu, "Save As...", NULL, cb_action, "saveas");
    menu_item(filemenu, "Export Netlist...", NULL, cb_action, "export");
    menu_item(filemenu, "Export Artwork (DXF)...", NULL, cb_action, "dxf");
    menu_item(filemenu, "Import Touchstone (.sNp)...", NULL, cb_action, "import");
    menu_item(filemenu, "Export Touchstone (.sNp)...", NULL, cb_action, "tsexport");
    menu_item(filemenu, "Remove Data File...", NULL, cb_action, "rmdata");
    menu_sep(filemenu);
    menu_item(filemenu, "Quit", "Ctrl+Q", cb_action, "quit");

    /* Components */
    form = titled_frame(leftpanel, "Components");
    XtVaSetValues(form, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, fr,
                  XmNtopOffset, 8,
                  XmNleftAttachment, XmATTACH_FORM,
                  XmNrightAttachment, XmATTACH_FORM,
                  XmNbottomAttachment, XmATTACH_FORM, NULL);
    fr = form;
    form = XtVaCreateManagedWidget("compForm", xmFormWidgetClass, fr, NULL);

    pulldown = XmCreatePulldownMenu(form, "palPull", NULL, 0);
    for (i = 0; i < npalettes; i++) {
        b = XtVaCreateManagedWidget("palItem", xmPushButtonGadgetClass, pulldown,
                                    XtVaTypedArg, XmNlabelString, XmRString,
                                    palettes[i], (int)strlen(palettes[i]) + 1,
                                    NULL);
        XtAddCallback(b, XmNactivateCallback, palette_opt_cb, (XtPointer)(long)i);
    }
    XtSetArg(args[0], XmNsubMenuId, pulldown);
    palette_option = XmCreateOptionMenu(form, "palOption", args, 1);
    XtVaSetValues(palette_option, XmNtopAttachment, XmATTACH_FORM,
                  XmNleftAttachment, XmATTACH_FORM,
                  XmNrightAttachment, XmATTACH_FORM,
                  XmNmarginWidth, 0, XmNmarginHeight, 0, NULL);
    XtUnmanageChild(XmOptionLabelGadget(palette_option));
    XtManageChild(palette_option);

    b = cmd_button(form, "** Done **", "menuButton");
    XtVaSetValues(b, XmNtopAttachment, XmATTACH_WIDGET,
                  XmNtopWidget, palette_option, XmNtopOffset, 4,
                  XmNleftAttachment, XmATTACH_FORM,
                  XmNrightAttachment, XmATTACH_FORM, NULL);
    XtAddCallback(b, XmNactivateCallback, done_cb, NULL);
    more = cmd_button(form, "More parts..", "menuButton");
    XtVaSetValues(more, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, b,
                  XmNtopOffset, 4,
                  XmNleftAttachment, XmATTACH_FORM,
                  XmNrightAttachment, XmATTACH_FORM, NULL);
    XtAddCallback(more, XmNactivateCallback, cb_action, "inspart");

    palette_rc = XtVaCreateManagedWidget("paletteRC", xmRowColumnWidgetClass, form,
                                         XmNtopAttachment, XmATTACH_WIDGET,
                                         XmNtopWidget, more, XmNtopOffset, 6,
                                         XmNleftAttachment, XmATTACH_FORM,
                                         XmNorientation, XmHORIZONTAL,
                                         XmNpacking, XmPACK_COLUMN,
                                         XmNnumColumns, 4,
                                         XmNspacing, 2, XmNmarginWidth, 2,
                                         XmNmarginHeight, 2, NULL);
    build_palette();
}

/* ------------------------------------------------------------------ */
/* desktop icons (design files of the current directory)              */
/* ------------------------------------------------------------------ */
/* the picture of a disk icon, on the background of its button
   (resource desktopIcon.background) */
static Pixmap disk_icon(const char *label, Pixel bg)
{
    Display *dpy = XtDisplay(toplevel);
    int w = 96, h = 62, tw;
    Pixmap pm = XCreatePixmap(dpy, RootWindowOfScreen(XtScreen(toplevel)),
                              w, h, DefaultDepthOfScreen(XtScreen(toplevel)));
    GC gc = XCreateGC(dpy, pm, 0, NULL);
    XFontStruct *fs = font_get(10);
    char buf[32];
    unsigned long white = WhitePixelOfScreen(XtScreen(toplevel));
    unsigned long black = BlackPixelOfScreen(XtScreen(toplevel));

    XSetForeground(dpy, gc, bg);
    XFillRectangle(dpy, pm, gc, 0, 0, w, h);
    /* cylinder */
    XSetForeground(dpy, gc, white);
    XFillRectangle(dpy, pm, gc, 26, 8, 44, 22);
    XFillArc(dpy, pm, gc, 26, 22, 44, 16, 0, 360 * 64);
    XSetForeground(dpy, gc, black);
    XDrawLine(dpy, pm, gc, 26, 8, 26, 30);
    XDrawLine(dpy, pm, gc, 70, 8, 70, 30);
    XDrawArc(dpy, pm, gc, 26, 22, 44, 16, 180 * 64, 180 * 64);
    XSetForeground(dpy, gc, white);
    XFillArc(dpy, pm, gc, 26, 1, 44, 14, 0, 360 * 64);
    XSetForeground(dpy, gc, black);
    XDrawArc(dpy, pm, gc, 26, 1, 44, 14, 0, 360 * 64);
    /* label box */
    strlcpy0(buf, label, sizeof buf);
    if (strlen(buf) > 14) buf[14] = 0;
    tw = XTextWidth(fs, buf, (int)strlen(buf));
    XSetForeground(dpy, gc, white);
    XFillRectangle(dpy, pm, gc, (w - tw) / 2 - 3, 44, tw + 6, 15);
    XSetForeground(dpy, gc, black);
    XDrawRectangle(dpy, pm, gc, (w - tw) / 2 - 3, 44, tw + 6, 15);
    XSetFont(dpy, gc, fs->fid);
    XDrawString(dpy, pm, gc, (w - tw) / 2, 55, buf, (int)strlen(buf));
    XFreeGC(dpy, gc);
    return pm;
}

static void dicon_cb(Widget w, XtPointer cd, XtPointer cb)
{
    /* The X multi-click time (default 200 ms) is too short for a
       normal double click, so detect it here as well: two activations
       of the same icon within DCLICK_MS. */
    enum { DCLICK_MS = 500 };
    static Widget last_w;
    static Time last_t;
    XmPushButtonCallbackStruct *pb = cb;
    const char *fn = cd;
    unsigned long mct = XtGetMultiClickTime(XtDisplay(w));
    Time t = 0;
    int dbl;
    if (pb->event && (pb->event->type == ButtonPress ||
                      pb->event->type == ButtonRelease))
        t = pb->event->xbutton.time;
    if (mct < DCLICK_MS) mct = DCLICK_MS;
    dbl = pb->click_count >= 2 ||
          (w == last_w && t && last_t && t - last_t <= mct);
    last_w = w;
    last_t = dbl ? 0 : t;
    if (dbl) {
        if (D->modified && !dlg_question("Discard changes to current design?"))
            return;
        hier_nav_reset();
        open_design_file(fn);
    } else
        status("%s  (double click to open)", fn);
}

/* the icons, sorted by name, fill columns top to bottom, the block of
   columns aligned on the right edge of the desktop; as many columns as
   needed, but never more than half of the desktop width (the rest are
   hidden and the last place holds a "+N more" icon that opens the file
   dialog) */
enum { DICON_W = 100, DICON_H = 72, DICON_TOP = 10 };
static Widget dmore;

static void dmore_cb(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cd; (void)cb;
    file_open();
}

static void place_dicons(void)
{
    Dimension dw, dh;
    int i, rows, maxcols, shown, ncols;
    if (!desktop) return;
    if (!ndicons) {
        if (dmore) { XtDestroyWidget(dmore); dmore = NULL; }
        return;
    }
    XtVaGetValues(desktop, XmNwidth, &dw, XmNheight, &dh, NULL);
    rows = ((int)dh - DICON_TOP) / DICON_H;
    if (rows < 1) rows = 1;
    maxcols = (int)dw / 2 / DICON_W;
    if (maxcols < 1) maxcols = 1;
    shown = rows * maxcols;
    if (dmore) { XtDestroyWidget(dmore); dmore = NULL; }
    if (ndicons > shown) {          /* keep the last place for "more" */
        char label[32];
        shown--;
        snprintf(label, sizeof label, "+%d more", ndicons - shown);
        Pixel bg;
        dmore = XtVaCreateWidget("desktopIcon", xmPushButtonWidgetClass,
                                 desktop, XmNlabelType, XmPIXMAP,
                                 XmNshadowThickness, 0, NULL);
        XtVaGetValues(dmore, XmNbackground, &bg, NULL);
        XtVaSetValues(dmore, XmNlabelPixmap, disk_icon(label, bg), NULL);
        XtManageChild(dmore);
        XtAddCallback(dmore, XmNactivateCallback, dmore_cb, NULL);
    }
    ncols = (ndicons < shown ? ndicons : shown) + (dmore != NULL) + rows - 1;
    ncols /= rows;      /* columns in use; the first one is the leftmost */
    for (i = 0; i < ndicons; i++) {
        if (i >= shown) {
            XtUnmanageChild(dicons[i]);
            continue;
        }
        XtVaSetValues(dicons[i],
                      XmNx, (Position)((int)dw - 104 -
                                      (ncols - 1 - i / rows) * DICON_W),
                      XmNy, (Position)(DICON_TOP + (i % rows) * DICON_H), NULL);
        XtManageChild(dicons[i]);
    }
    if (dmore)
        XtVaSetValues(dmore,
                      XmNx, (Position)((int)dw - 104 -
                                      (ncols - 1 - shown / rows) * DICON_W),
                      XmNy, (Position)(DICON_TOP + (shown % rows) * DICON_H),
                      NULL);
}

static void desktop_resize(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cd; (void)cb;
    place_dicons();
}

static int name_cmp(const void *a, const void *b)
{
    return strcasecmp(*(char *const *)a, *(char *const *)b);
}

void desktop_refresh_icons(void)
{
    DIR *d;
    struct dirent *e;
    char **names = NULL;
    int i, n = 0;
    for (i = 0; i < ndicons; i++) {
        char *fn = NULL;
        XtVaGetValues(dicons[i], XmNuserData, &fn, NULL);
        XtDestroyWidget(dicons[i]);
        free(fn);
    }
    ndicons = 0;
    d = opendir(".");
    if (!d) return;
    while ((e = readdir(d))) {
        size_t L = strlen(e->d_name);
        if (L < 5 || strcmp(e->d_name + L - 4, ".dsn")) continue;
        names = realloc(names, (n + 1) * sizeof *names);
        names[n++] = xstrdup(e->d_name);
    }
    closedir(d);
    qsort(names, n, sizeof *names, name_cmp);
    dicons = realloc(dicons, (n ? n : 1) * sizeof *dicons);
    for (i = 0; i < n; i++) {
        char label[64], *fn = names[i];
        Widget b;
        Pixel bg;
        strlcpy0(label, fn, sizeof label);
        if (strlen(fn) - 4 < sizeof label) label[strlen(fn) - 4] = 0;
        b = XtVaCreateWidget("desktopIcon", xmPushButtonWidgetClass,
                             desktop, XmNlabelType, XmPIXMAP,
                             XmNshadowThickness, 0,
                             XmNmultiClick, XmMULTICLICK_KEEP,
                             XmNuserData, fn, NULL);
        XtVaGetValues(b, XmNbackground, &bg, NULL);
        XtVaSetValues(b, XmNlabelPixmap, disk_icon(label, bg), NULL);
        XtAddCallback(b, XmNactivateCallback, dicon_cb, fn);
        dicons[ndicons++] = b;
    }
    free(names);
    place_dicons();
}

/* ------------------------------------------------------------------ */
/* file handling                                                      */
/* ------------------------------------------------------------------ */
void open_design_file(const char *fn)
{
    Plot *p;
    if (!design_load(fn)) {
        char msg[1200];
        snprintf(msg, sizeof msg, "cannot load design file\n%s", fn);
        dlg_error(msg);
        return;
    }
    sim_clear_all();
    data_load_pending();
    schem_set_annotate(-1);
    monte_set_report(NULL);
    schem_open();
    schem_fit();
    for (p = D->plots; p; p = p->next) plot_open(p);
    update_title();
    artwork_refresh();
    status("loaded %s", fn);
    if (results_load()) {           /* the last results, if kept */
        plots_redraw_all();
        schem_redraw();
    }
}

void file_new(void)
{
    if (D->modified && !dlg_question("Discard changes to current design?"))
        return;
    hier_nav_reset();
    design_new();
    sim_clear_all();
    artwork_close();
    schem_open();
    schem_redraw();
    update_title();
    status("new design");
}

static void open_cb(const char *fn, void *d)
{
    (void)d;
    hier_nav_reset();
    open_design_file(fn);
}

/* ------------------------------------------------------------------ */
/* hierarchy navigation                                               */
/* ------------------------------------------------------------------ */
/* unsaved changes before leaving a design: 1 = go on */
static int save_before_leaving(const char *where)
{
    char msg[1300];
    if (!D->modified) return 1;
    if (!D->filename[0]) {
        dlg_error("save the design first (File > Save As)");
        return 0;
    }
    snprintf(msg, sizeof msg, "Save the changes to %s\nbefore %s?",
             D->filename, where);
    if (!dlg_question(msg)) return 0;
    if (!design_save(D->filename)) {
        dlg_error("cannot save the design");
        return 0;
    }
    return 1;
}

void hier_push_into(Comp *c)
{
    char path[PATH_MAX + 100], parent[1024];
    if (!c || !hier_is_sub(c)) return;
    if (!*comp_param(c, "File")) {
        status("%s has no sub-design file: set File first (e)", c->name);
        return;
    }
    if (!hier_def_for(comp_param(c, "File"), D->filename, path, sizeof path)) {
        char msg[1300];
        snprintf(msg, sizeof msg, "cannot find the sub-design\n%.1200s", path);
        dlg_error(msg);
        return;
    }
    if (!D->filename[0]) {
        dlg_error("save the design first (File > Save As)");
        return;
    }
    if (!save_before_leaving("opening the sub-design")) return;
    strlcpy0(parent, D->filename, sizeof parent);
    hier_nav_push(parent);
    open_design_file(path);
    if (strcmp(D->filename, path)) { hier_nav_pop(); return; }
    update_title();
    {
        const char *a = strrchr(path, '/'), *b = strrchr(parent, '/');
        status("in sub-design %s (u = up to %s)", a ? a + 1 : path,
               b ? b + 1 : parent);
    }
}

void hier_pop(void)
{
    const char *parent;
    char p[1024];
    if (!hier_nav_depth()) { status("this is the top-level design"); return; }
    if (!save_before_leaving("going up to the parent design")) return;
    parent = hier_nav_pop();
    strlcpy0(p, parent, sizeof p);
    open_design_file(p);            /* the SUB pins follow the saved
                                       sub-design */
    update_title();
}

void file_open(void)
{
    if (D->modified && !dlg_question("Discard changes to current design?"))
        return;
    dlg_file("OPEN DESIGN", "*.dsn", 0, open_cb, NULL);
}

static void saveas_cb(const char *fn, void *d)
{
    char name[1100], old[1024];
    size_t L = strlen(fn);
    (void)d;
    if (L < 4 || strcmp(fn + L - 4, ".dsn"))
        snprintf(name, sizeof name, "%s.dsn", fn);
    else
        strlcpy0(name, fn, sizeof name);
    strlcpy0(old, D->filename, sizeof old);
    if (!design_save(name)) { dlg_error("cannot write file"); return; }
    if (strcmp(old, name)) results_save();  /* Save As: the results too */
    update_title();
    desktop_refresh_icons();
    status("saved %s", name);
}

void file_save(void)
{
    if (!D->filename[0]) { file_save_as(); return; }
    saveas_cb(D->filename, NULL);
}

void file_save_as(void)
{
    dlg_file("SAVE DESIGN", "*.dsn", 1, saveas_cb, NULL);
}

static void export_cb(const char *fn, void *d)
{
    char err[256];
    char *n;
    FILE *f;
    (void)d;
    n = netlist_generate(".", err, sizeof err);
    f = fopen(fn, "w");
    if (!f) { dlg_error("cannot write file"); free(n); return; }
    fputs(n, f);
    fclose(f);
    free(n);
    status("netlist written to %s", fn);
}

void file_export_netlist(void)
{
    dlg_file("EXPORT NETLIST", "*.cir", 1, export_cb, NULL);
}

void app_quit(void)
{
    if (D->modified && !dlg_question("Design modified. Quit anyway?"))
        return;
    sim_cleanup();
    exit(0);
}

static void wm_close(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cd; (void)cb;
    app_quit();
}

static void on_signal(int s)
{
    sim_cleanup();
    signal(s, SIG_DFL);
    raise(s);
}

/* ------------------------------------------------------------------ */
int main(int argc, char **argv)
{
    Widget bar, sbar;
    Atom wmdel;

    /* XMDS_DEBUG / XMDS_CORES / XMDS_THREADS, also for the modes below
       that do not start the GUI */
    sim_env_init();

    /* batch netlister: xmds -netlist design.dsn  (no X needed) */
    if (argc == 3 && !strcmp(argv[1], "-netlist")) {
        char err[256];
        char *n;
        complib_init();
        if (!design_load(argv[2])) {
            fprintf(stderr, "xmds: cannot load %s\n", argv[2]);
            return 1;
        }
        n = netlist_generate(".", err, sizeof err);
        fputs(n, stdout);
        free(n);
        if (err[0]) { fprintf(stderr, "xmds: %s\n", err); return 2; }
        if (netlist_warning[0]) fprintf(stderr, "xmds: %s\n", netlist_warning);
        return 0;
    }
    /* xmds -opteval design.dsn original.dsn values.txt : one evaluation
       for the ASCO optimizer (see optim.c) */
    if (argc > 1 && !strcmp(argv[1], "-opteval"))
        return optim_eval_main(argc, argv);
    /* xmds -monte design.dsn : Monte Carlo analysis, report on stdout */
    if (argc > 1 && (!strcmp(argv[1], "-monte") || !strcmp(argv[1], "-sweep")))
        return monte_main(argc, argv);
    /* xmds -touchstone design.dsn out.sNp ... : simulate and export */
    if (argc > 1 && !strcmp(argv[1], "-touchstone"))
        return touchstone_export_main(argc, argv);
    /* xmds -dxf design.dsn out.dxf [unit] : artwork of the design */
    if (argc > 1 && !strcmp(argv[1], "-dxf"))
        return artwork_main(argc, argv);
    /* xmds -dump file.s2p : print a parsed Touchstone file */
    if (argc == 3 && !strcmp(argv[1], "-dump"))
        return touchstone_dump(argv[2]);
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "-help"))) {
        printf("usage: xmds [Xt options] [design.dsn]\n"
               "       xmds -netlist design.dsn   (print ngspice netlist)\n"
               "       xmds -dump file.s2p        (print parsed Touchstone data)\n"
               "       xmds -touchstone design.dsn out.sNp [dataset] [MA|DB|RI] [Hz|kHz|MHz|GHz]\n"
               "                                  (simulate, write S-parameters)\n"
               "       xmds -monte design.dsn     (Monte Carlo analysis, report)\n"
               "       xmds -sweep design.dsn     (parameter sweep, report)\n"
               "       xmds -dxf design.dsn out.dxf [mm|um|mil|inch] [-nonames]\n"
               "                                  (artwork of the circuit, DXF file)\n"
               "       xmds -opteval copy.dsn design.dsn values.txt\n"
               "                                  (one optimizer trial, run by ASCO)\n"
               "environment: XMDS_NGSPICE = ngspice executable\n"
               "             XMDS_ASCO    = ASCO optimizer executable\n"
               "             XMDS_CORES   = parallel ngspice runs "
               "(Monte Carlo, sweep)\n"
               "             XMDS_THREADS = OpenMP threads of one ngspice run\n"
               "             XMDS_DEBUG   = 1: keep every intermediate file\n"
               "             TMPDIR       = where the temporary directory "
               "is created\n");
        return 0;
    }

    XtSetLanguageProc(NULL, NULL, NULL);
    toplevel = XtVaOpenApplication(&app, "XMds", NULL, 0, &argc, argv,
                                   fallback, applicationShellWidgetClass,
                                   XmNwidth, 1240, XmNheight, 860,
                                   XmNtitle, "xMDS", XmNiconName, "xMDS",
                                   XmNdeleteResponse, XmDO_NOTHING, NULL);
    /* Xt has set the user's locale; numbers in symbols, design files,
     * netlists and Touchstone files always use a decimal point, so keep
     * the "C" numeric conventions whatever LANG says (fr_FR, de_DE...) */
    setlocale(LC_NUMERIC, "C");
    XtVaGetValues(toplevel, XmNcolormap, &cmap, NULL);
    complib_init();
    sim_init();
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    design_new();

    mainform = XtVaCreateManagedWidget("main", xmFormWidgetClass, toplevel,
                                       NULL);
    build_cmdbar(mainform, &bar);

    sbar = XtVaCreateManagedWidget("statusBar", xmFormWidgetClass, mainform,
                                   XmNleftAttachment, XmATTACH_FORM,
                                   XmNrightAttachment, XmATTACH_FORM,
                                   XmNbottomAttachment, XmATTACH_FORM,
                                   XmNshadowThickness, 2,
                                   XmNshadowType, XmSHADOW_OUT, NULL);
    coordw = XtVaCreateManagedWidget("coords", xmLabelWidgetClass, sbar,
                                     XmNrightAttachment, XmATTACH_FORM,
                                     XmNtopAttachment, XmATTACH_FORM,
                                     XmNbottomAttachment, XmATTACH_FORM,
                                     XmNwidth, 220, XmNrecomputeSize, False,
                                     XmNalignment, XmALIGNMENT_END,
                                     XtVaTypedArg, XmNlabelString, XmRString,
                                     " ", 2, NULL);
    statusw = XtVaCreateManagedWidget("statusLine", xmTextFieldWidgetClass, sbar,
                                      XmNleftAttachment, XmATTACH_FORM,
                                      XmNrightAttachment, XmATTACH_WIDGET,
                                      XmNrightWidget, coordw,
                                      XmNtopAttachment, XmATTACH_FORM,
                                      XmNbottomAttachment, XmATTACH_FORM,
                                      XmNeditable, False,
                                      XmNcursorPositionVisible, False,
                                      XmNshadowThickness, 0,
                                      XmNtraversalOn, False, NULL);

    build_leftpanel(mainform, bar, sbar);

    desktop = XtVaCreateManagedWidget("desktop", xmDrawingAreaWidgetClass,
                                      mainform,
                                      XmNtopAttachment, XmATTACH_WIDGET,
                                      XmNtopWidget, bar,
                                      XmNleftAttachment, XmATTACH_WIDGET,
                                      XmNleftWidget, leftpanel,
                                      XmNrightAttachment, XmATTACH_FORM,
                                      XmNbottomAttachment, XmATTACH_WIDGET,
                                      XmNbottomWidget, sbar,
                                      XmNresizePolicy, XmRESIZE_NONE,
                                      XmNmarginWidth, 0, XmNmarginHeight, 0,
                                      NULL);
    XtAddCallback(desktop, XmNresizeCallback, desktop_resize, NULL);

    wmdel = XmInternAtom(XtDisplay(toplevel), "WM_DELETE_WINDOW", False);
    XmAddWMProtocolCallback(toplevel, wmdel, wm_close, NULL);

    XtRealizeWidget(toplevel);
    desktop_refresh_icons();

    if (argc > 1) open_design_file(argv[1]);
    else {
        schem_open();
        update_title();
        status("select: object or command");
    }
    XtAppMainLoop(app);
    return 0;
}
