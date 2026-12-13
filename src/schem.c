/*
 * xMDS - schem.c : the CIRCUIT PAGE window (schematic editor)
 */
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <strings.h>
#include <math.h>
#include <X11/keysym.h>
#include <X11/cursorfont.h>
#include <Xm/Form.h>
#include <Xm/RowColumn.h>
#include <Xm/PushB.h>
#include <Xm/DrawingA.h>
#include "xmds.h"

static MdiWin *win;
static Widget canvas;
static Pixmap scene, back;
static int pw, ph;
static GC gc;
static double scale = 14.0;          /* pixels per grid unit        */
static double vx = -30, vy = -20;    /* world coords of pixel (0,0) */
static int grid_on = 1, showparams = 1, annotate = 1, annot_valid = 0;
static int shownodes = 0;
static SchMode mode = M_SELECT;
static const CompDef *ins_def;
static int ins_rot, ins_mir;
static int cur_wx, cur_wy, cur_in;
static int wire_active, wsx, wsy, wire_hfirst = 1;
static int press_sx, press_sy, press_wx, press_wy, press_pending;
static int drag_dx, drag_dy, attach_ax, attach_ay;
static int box_x0, box_y0, box_x1, box_y1, box_add;
static double pan_vx, pan_vy;
static Time last_click;
static int last_cx, last_cy;

typedef struct { Wire *w; int end; int horiz; } Stretch;
static Stretch *stretch;
static int nstretch;

MdiWin *schem_win(void) { return win; }
int schem_get_annotate(void) { return annotate; }
int schem_get_showparams(void) { return showparams; }

/* ------------------------------------------------------------------ */
static int sx(double wx) { return (int)lrint((wx - vx) * scale); }
static int sy(double wy) { return (int)lrint((wy - vy) * scale); }
static double wxf(int px) { return px / scale + vx; }
static double wyf(int py) { return py / scale + vy; }

static int fontpx(void)
{
    int f = (int)lrint(scale * 0.8);
    if (f < 6) f = 6;
    if (f > 20) f = 20;
    return f;
}

static void present(void);

static const char *mode_prompt(void)
{
    switch (mode) {
    case M_INSERT: return "INSERT: click to place, r rotate, m mirror, "
                          "Esc/right button = done";
    case M_WIRE: return wire_active ?
        "WIRE: click next point, double click/right button ends, "
        "space flips corner" : "WIRE: click start point, Esc = done";
    case M_ATTACH: return "click to drop, Esc cancels";
    case M_PICK_DELETE: return "DELETE: select object to delete";
    case M_PICK_MOVE: return "MOVE: select object to move";
    case M_PICK_COPY: return "COPY: select object to copy";
    case M_PICK_ROTATE: return "ROTATE: select object to rotate";
    case M_PICK_EDIT: return "EDIT: select component to edit";
    case M_PICK_TOGGLE: return "ACTIVATE/DEACTIVATE: select a component";
    case M_PICK_SHORT: return "DEACTIVATE AND SHORT: select a component";
    default: return "select: object or command";
    }
}

void schem_set_mode(SchMode m)
{
    if (mode == M_ATTACH && m != M_ATTACH) {
        /* drop in place */
        design_modified();
    }
    mode = m;
    wire_active = 0;
    if (m != M_INSERT) ins_def = NULL;
    prompt("%s", mode_prompt());
    if (canvas) present();
}

void schem_update_title(void)
{
    char buf[256];
    const char *fn = D->filename[0] ? D->filename : "untitled";
    const char *b = strrchr(fn, '/');
    char nm[128];
    if (!win) return;
    strlcpy0(nm, b ? b + 1 : fn, sizeof nm);
    if (strlen(nm) > 4 && !strcmp(nm + strlen(nm) - 4, ".dsn"))
        nm[strlen(nm) - 4] = 0;
    snprintf(buf, sizeof buf, "[rw] %s: CIRCUIT PAGE 1%s", nm,
             D->modified ? " *" : "");
    mdi_set_title(win, buf);
}

/* ------------------------------------------------------------------ */
/* text lines shown next to a component                               */
/* ------------------------------------------------------------------ */
static int comp_lines(const Comp *c, char lines[][VALLEN + NAMELEN + 4], int max)
{
    int n = 0, i;
    CompKind k = c->def->kind;
    const char *type;
    if (k == CK_GROUND || k == CK_TEXT) return 0;
    if (k == CK_NETLABEL) {
        strlcpy0(lines[n++], comp_param(c, "Net"), VALLEN);
        return n;
    }
    strlcpy0(lines[n++], c->name, NAMELEN);
    if (!showparams) return n;
    type = comp_model_type(c);
    for (i = 0; i < c->def->nparams && n < max; i++) {
        const ParamDef *p = &c->def->params[i];
        int nopins = c->def->npins == 0;
        if (!c->val[i][0]) continue;
        if (!p->vis && (!nopins || k == CK_OPTIM)) continue;
        /* the parameters that do not apply to the model in use, and the
           built-in model parameters with a model file */
        if (!param_visible(c->def, i, type)) continue;
        /* PSWEEP: the second variable's lines only when it is used */
        if (k == CK_OPTIM && !strcmp(c->def->name, "PSWEEP") &&
            strlen(p->name) > 1 && p->name[strlen(p->name) - 1] == '2' &&
            !*comp_param(c, "Var2"))
            continue;
        if (k == CK_VAR || k == CK_SPICE ||
            (k == CK_OPTIM && !strncmp(p->name, "Var", 3) &&
             isdigit((unsigned char)p->name[3]) &&
             strcmp(c->def->name, "PSWEEP")))
            snprintf(lines[n++], VALLEN + NAMELEN + 4, "%s", c->val[i]);
        else
            snprintf(lines[n++], VALLEN + NAMELEN + 4, "%s=%s", p->name,
                     c->val[i]);
    }
    return n;
}

static void draw_comp_text(Drawable dr, const Comp *c, unsigned long namecol,
                           unsigned long parcol)
{
    Display *dpy = XtDisplay(canvas);
    char lines[MAXPARAMS + 2][VALLEN + NAMELEN + 4];
    int n = comp_lines(c, lines, MAXPARAMS + 1), i, x, y, lh;
    double bb[4];
    XFontStruct *fs = font_get(fontpx() > 7 ? fontpx() - 1 : fontpx());

    if (!n) return;
    XSetFont(dpy, gc, fs->fid);
    lh = fs->ascent + fs->descent;
    comp_bbox(c, bb);
    if (c->def->npins == 0) {               /* boxes: text below */
        x = sx(bb[0]) + 2;
        y = sy(bb[3]) + fs->ascent + 2;
    } else if (c->def->kind == CK_NETLABEL) {
        int w = XTextWidth(fs, lines[0], (int)strlen(lines[0]));
        if (bb[2] - bb[0] >= bb[3] - bb[1]) {
            x = sx((bb[0] + bb[2]) / 2) - w / 2;
            y = sy(bb[1]) - fs->descent - 2;
        } else {
            x = sx(bb[2]) + 3;
            y = sy((bb[1] + bb[3]) / 2) + fs->ascent / 2;
        }
        XSetForeground(dpy, gc, namecol);
        XDrawString(dpy, dr, gc, x, y, lines[0], (int)strlen(lines[0]));
        return;
    } else if (bb[2] - bb[0] > bb[3] - bb[1] + 0.01) {   /* horizontal */
        x = sx(bb[0]);
        y = sy(bb[1]) - 3 - (n - 1) * lh - fs->descent;
    } else {                                 /* vertical: right side */
        x = sx(bb[2]) + 4;
        y = sy(bb[1]) + fs->ascent;
    }
    for (i = 0; i < n; i++) {
        XSetForeground(dpy, gc, i == 0 ? namecol : parcol);
        XDrawString(dpy, dr, gc, x, y + i * lh, lines[i], (int)strlen(lines[i]));
    }
}

static void draw_text_comp(Drawable dr, const Comp *c, unsigned long col)
{
    Display *dpy = XtDisplay(canvas);
    const char *t = comp_param(c, "Text");
    int f = (int)lrint(scale * 1.0), lh, line = 0;
    XFontStruct *fs;
    char buf[VALLEN];
    int k = 0;
    if (f < 6) f = 6;
    if (f > 24) f = 24;
    fs = font_get(f);
    lh = (int)lrint(scale * 1.1);
    XSetFont(dpy, gc, fs->fid);
    XSetForeground(dpy, gc, col);
    for (;; t++) {
        if (!*t || (t[0] == '\\' && t[1] == 'n')) {
            buf[k] = 0;
            XDrawString(dpy, dr, gc, sx(c->x), sy(c->y) + line * lh +
                        fs->ascent / 2, buf, k);
            line++;
            k = 0;
            if (!*t) break;
            t++;
            continue;
        }
        if (k < VALLEN - 1) buf[k++] = *t;
    }
}

/* ------------------------------------------------------------------ */
/* scene                                                              */
/* ------------------------------------------------------------------ */
static void ensure_pixmaps(void)
{
    Dimension w, h;
    Display *dpy = XtDisplay(canvas);
    XtVaGetValues(canvas, XmNwidth, &w, XmNheight, &h, NULL);
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (scene && w == pw && h == ph) return;
    if (scene) { XFreePixmap(dpy, scene); XFreePixmap(dpy, back); }
    pw = w; ph = h;
    scene = XCreatePixmap(dpy, XtWindow(canvas), pw, ph,
                          DefaultDepthOfScreen(XtScreen(canvas)));
    back = XCreatePixmap(dpy, XtWindow(canvas), pw, ph,
                         DefaultDepthOfScreen(XtScreen(canvas)));
}

static void draw_annotation(Drawable dr)
{
    Display *dpy = XtDisplay(canvas);
    Dataset *op = NULL, *d;
    XFontStruct *fs = font_get(fontpx() > 7 ? fontpx() - 1 : 7);
    int i;
    if (!annotate || !annot_valid) return;
    for (d = datasets; d; d = d->next)
        if (!strcmp(d->analysis, "op")) { op = d; break; }
    if (!op) return;
    XSetFont(dpy, gc, fs->fid);
    for (i = 0; i < nnode_annot; i++) {
        char nm[NAMELEN + 4], txt[64];
        int k;
        snprintf(nm, sizeof nm, "v(%s)", node_annot[i].node);
        k = dataset_var(op, nm);
        if (k < 0) continue;
        fmt_eng(op->re[k][0], "V", txt, sizeof txt);
        {
            int x = sx(node_annot[i].x) + 4, y = sy(node_annot[i].y) + fs->ascent + 3;
            int w = XTextWidth(fs, txt, (int)strlen(txt));
            XSetForeground(dpy, gc, color("#ffffc0"));
            XFillRectangle(dpy, dr, gc, x - 1, y - fs->ascent, w + 2,
                           fs->ascent + fs->descent);
            XSetForeground(dpy, gc, color("#0000c0"));
            XDrawString(dpy, dr, gc, x, y, txt, (int)strlen(txt));
        }
    }
}

/* a deactivated component: crossed out, "OFF"; deactivated and
   shorted: also a line joining its pins, "SHORT" */
static void draw_disabled(Drawable dr, const Comp *c)
{
    Display *dpy = XtDisplay(canvas);
    double bb[4];
    int x0, y0, x1, y1, t;
    XFontStruct *fs = font_get(fontpx());
    comp_bbox(c, bb);
    x0 = sx(bb[0]); y0 = sy(bb[1]); x1 = sx(bb[2]); y1 = sy(bb[3]);
    if (x0 > x1) { t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { t = y0; y0 = y1; y1 = t; }
    XSetForeground(dpy, gc, color("#e03030"));
    XSetLineAttributes(dpy, gc, 2, LineSolid, CapRound, JoinRound);
    XDrawLine(dpy, dr, gc, x0, y0, x1, y1);
    XDrawLine(dpy, dr, gc, x0, y1, x1, y0);
    if (c->disabled == 2 && c->def->npins > 1) {
        int k, px0, py0, px, py;
        XSetForeground(dpy, gc, color("#008000"));
        XSetLineAttributes(dpy, gc, 3, LineSolid, CapRound, JoinRound);
        comp_pin_pos(c, 0, &px0, &py0);
        for (k = 1; k < c->def->npins; k++) {
            comp_pin_pos(c, k, &px, &py);
            XDrawLine(dpy, dr, gc, sx(px0), sy(py0), sx(px), sy(py));
        }
        XSetFont(dpy, gc, fs->fid);
        XDrawString(dpy, dr, gc, x1 + 3, y0 + fs->ascent, "SHORT", 5);
        XSetLineAttributes(dpy, gc, 1, LineSolid, CapRound, JoinRound);
        return;
    }
    XSetFont(dpy, gc, fs->fid);
    XDrawString(dpy, dr, gc, x1 + 3, y0 + fs->ascent, "OFF", 3);
}

/* the netlist node name of every net (SET > Show Node Names) */
static void draw_nodes(Drawable dr)
{
    Display *dpy = XtDisplay(canvas);
    XFontStruct *fs = font_get(fontpx() > 7 ? fontpx() - 1 : 7);
    int i;
    if (!shownodes) return;
    netlist_connectivity();         /* names as in the netlist */
    XSetFont(dpy, gc, fs->fid);
    for (i = 0; i < nnode_annot; i++) {
        const char *txt = node_annot[i].node;
        int w = XTextWidth(fs, txt, (int)strlen(txt));
        int x = sx(node_annot[i].x) - w - 4, y = sy(node_annot[i].y) - 4;
        XSetForeground(dpy, gc, color("#d8f0d8"));
        XFillRectangle(dpy, dr, gc, x - 2, y - fs->ascent - 1, w + 4,
                       fs->ascent + fs->descent + 2);
        XSetForeground(dpy, gc, color("#006000"));
        XDrawRectangle(dpy, dr, gc, x - 2, y - fs->ascent - 1, w + 4,
                       fs->ascent + fs->descent + 2);
        XDrawString(dpy, dr, gc, x, y, txt, (int)strlen(txt));
    }
}

static void draw_scene(void)
{
    Display *dpy = XtDisplay(canvas);
    Comp *c;
    Wire *w;
    int lw = scale >= 18 ? 2 : 1;
    unsigned long black = color("black"), red = color("red");
    unsigned long simcol = color("#000090"), parcol = color("#303090");

    ensure_pixmaps();
    {
        Pixel bg;                   /* resource canvas.background */
        XtVaGetValues(canvas, XmNbackground, &bg, NULL);
        XSetForeground(dpy, gc, bg);
    }
    XFillRectangle(dpy, scene, gc, 0, 0, pw, ph);

    if (grid_on) {
        int step = scale >= 7 ? 1 : 5, gx, gy;
        int x0 = (int)floor(wxf(0)), x1 = (int)ceil(wxf(pw));
        int y0 = (int)floor(wyf(0)), y1 = (int)ceil(wyf(ph));
        XSetForeground(dpy, gc, color("#a0a0b8"));
        x0 -= ((x0 % step) + step) % step;
        y0 -= ((y0 % step) + step) % step;
        for (gx = x0; gx <= x1; gx += step)
            for (gy = y0; gy <= y1; gy += step) {
                if ((gx % 5 == 0 && gy % 5 == 0) && scale >= 7)
                    XFillRectangle(dpy, scene, gc, sx(gx), sy(gy), 2, 2);
                else
                    XDrawPoint(dpy, scene, gc, sx(gx), sy(gy));
            }
    }

    /* wires */
    XSetLineAttributes(dpy, gc, lw, LineSolid, CapRound, JoinRound);
    for (w = D->wires; w; w = w->next) {
        XSetForeground(dpy, gc, w->sel ? red : color("#000080"));
        XDrawLine(dpy, scene, gc, sx(w->x1), sy(w->y1), sx(w->x2), sy(w->y2));
    }
    /* components */
    for (c = D->comps; c; c = c->next) {
        unsigned long parg = color("#909090");
        unsigned long col = c->sel ? red :
            (c->def->npins == 0 ? simcol : c->def->parasitic ? parg : black);
        XSetForeground(dpy, gc, col);
        XSetLineAttributes(dpy, gc, lw, LineSolid, CapRound, JoinRound);
        if (c->def->kind == CK_TEXT)
            draw_text_comp(scene, c, c->sel ? red : color("#600060"));
        else {
            if (c->disabled && !c->sel) XSetForeground(dpy, gc, color("#a0a0a8"));
            symbol_draw(scene, gc, c->def->symbol, sx(c->x), sy(c->y), scale,
                        c->rot, c->mir, fontpx());
        }
        if (c->disabled) {
            unsigned long g = color("#a0a0a8");
            draw_comp_text(scene, c, c->sel ? red : g, c->sel ? red : g);
            draw_disabled(scene, c);
        } else if (c->def->parasitic)
            draw_comp_text(scene, c, c->sel ? red : parg, c->sel ? red : parg);
        else
            draw_comp_text(scene, c, c->sel ? red : black, c->sel ? red : parcol);
    }
    /* junction dots and open pins */
    XSetLineAttributes(dpy, gc, 1, LineSolid, CapRound, JoinRound);
    {
        int r = scale >= 10 ? 3 : 2, k;
        XSetForeground(dpy, gc, color("#000080"));
        for (w = D->wires; w; w = w->next) {
            int e;
            for (e = 0; e < 2; e++) {
                int x = e ? w->x2 : w->x1, y = e ? w->y2 : w->y1;
                if (netlist_point_info(x, y) >= 3)
                    XFillArc(dpy, scene, gc, sx(x) - r, sy(y) - r, 2 * r, 2 * r,
                             0, 360 * 64);
            }
        }
        XSetForeground(dpy, gc, color("#d00000"));
        for (c = D->comps; c; c = c->next)
            for (k = 0; k < c->def->npins; k++) {
                int x, y;
                if (!strcmp(c->def->name, "MCLIN"))
                    continue;       /* open coupled-line ends are normal */
                comp_pin_pos(c, k, &x, &y);
                if (netlist_point_info(x, y) == 1)
                    XDrawRectangle(dpy, scene, gc, sx(x) - 2, sy(y) - 2, 4, 4);
            }
    }
    draw_annotation(scene);
    draw_nodes(scene);
}

static void draw_overlay(Drawable dr)
{
    Display *dpy = XtDisplay(canvas);
    if (mode == M_INSERT && ins_def && cur_in) {
        XSetForeground(dpy, gc, color("#a000a0"));
        XSetLineAttributes(dpy, gc, 1, LineSolid, CapRound, JoinRound);
        symbol_draw(dr, gc, ins_def->symbol, sx(cur_wx), sy(cur_wy), scale,
                    ins_rot, ins_mir, fontpx());
    }
    if (mode == M_WIRE) {
        XSetForeground(dpy, gc, color("#00a000"));
        XSetLineAttributes(dpy, gc, 1, LineSolid, CapRound, JoinRound);
        if (wire_active) {
            int mx = wire_hfirst ? cur_wx : wsx, my = wire_hfirst ? wsy : cur_wy;
            XDrawLine(dpy, dr, gc, sx(wsx), sy(wsy), sx(mx), sy(my));
            XDrawLine(dpy, dr, gc, sx(mx), sy(my), sx(cur_wx), sy(cur_wy));
        }
        if (cur_in) {
            XDrawLine(dpy, dr, gc, sx(cur_wx) - 6, sy(cur_wy), sx(cur_wx) + 6,
                      sy(cur_wy));
            XDrawLine(dpy, dr, gc, sx(cur_wx), sy(cur_wy) - 6, sx(cur_wx),
                      sy(cur_wy) + 6);
        }
    }
    if (mode == M_BOX) {
        int x = box_x0 < box_x1 ? box_x0 : box_x1;
        int y = box_y0 < box_y1 ? box_y0 : box_y1;
        XSetForeground(dpy, gc, color("#0060ff"));
        XSetLineAttributes(dpy, gc, 1, LineOnOffDash, CapButt, JoinMiter);
        XDrawRectangle(dpy, dr, gc, x, y, abs(box_x1 - box_x0),
                       abs(box_y1 - box_y0));
        XSetLineAttributes(dpy, gc, 1, LineSolid, CapRound, JoinRound);
    }
}

static void present(void)
{
    Display *dpy;
    if (!canvas || !XtIsRealized(canvas) || !scene) return;
    dpy = XtDisplay(canvas);
    XCopyArea(dpy, scene, back, gc, 0, 0, pw, ph, 0, 0);
    draw_overlay(back);
    XCopyArea(dpy, back, XtWindow(canvas), gc, 0, 0, pw, ph, 0, 0);
}

void schem_redraw(void)
{
    if (!canvas || !XtIsRealized(canvas)) return;
    draw_scene();
    present();
}

/* ------------------------------------------------------------------ */
/* hit testing / selection                                            */
/* ------------------------------------------------------------------ */
static Comp *hit_comp(double wx, double wy)
{
    Comp *c, *hit = NULL;
    for (c = D->comps; c; c = c->next) {
        double bb[4];
        comp_bbox(c, bb);
        if (wx >= bb[0] - 0.2 && wx <= bb[2] + 0.2 &&
            wy >= bb[1] - 0.2 && wy <= bb[3] + 0.2)
            hit = c;
    }
    return hit;
}

static Wire *hit_wire(int px, int py)
{
    Wire *w, *best = NULL;
    double bestd = 5.0;
    for (w = D->wires; w; w = w->next) {
        double x1 = sx(w->x1), y1 = sy(w->y1), x2 = sx(w->x2), y2 = sy(w->y2);
        double dx = x2 - x1, dy = y2 - y1, L2 = dx * dx + dy * dy, t, d;
        t = L2 > 0 ? ((px - x1) * dx + (py - y1) * dy) / L2 : 0;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        d = hypot(px - (x1 + t * dx), py - (y1 + t * dy));
        if (d < bestd) { bestd = d; best = w; }
    }
    return best;
}

static int nselected(void)
{
    Comp *c;
    Wire *w;
    int n = 0;
    for (c = D->comps; c; c = c->next) n += c->sel;
    for (w = D->wires; w; w = w->next) n += w->sel;
    return n;
}

void schem_select_all(int on)
{
    Comp *c;
    Wire *w;
    for (c = D->comps; c; c = c->next) c->sel = on;
    for (w = D->wires; w; w = w->next) w->sel = on;
    schem_redraw();
}

void schem_select_kind(int comps, int wires)
{
    Comp *c;
    Wire *w;
    for (c = D->comps; c; c = c->next) c->sel = comps;
    for (w = D->wires; w; w = w->next) w->sel = wires;
    schem_redraw();
}

static void select_box(void)
{
    double x0 = wxf(box_x0 < box_x1 ? box_x0 : box_x1);
    double x1 = wxf(box_x0 < box_x1 ? box_x1 : box_x0);
    double y0 = wyf(box_y0 < box_y1 ? box_y0 : box_y1);
    double y1 = wyf(box_y0 < box_y1 ? box_y1 : box_y0);
    Comp *c;
    Wire *w;
    if (!box_add) schem_select_all(0);
    for (c = D->comps; c; c = c->next) {
        double bb[4];
        comp_bbox(c, bb);
        if (bb[0] >= x0 && bb[2] <= x1 && bb[1] >= y0 && bb[3] <= y1) c->sel = 1;
    }
    for (w = D->wires; w; w = w->next)
        if (w->x1 >= x0 && w->x1 <= x1 && w->x2 >= x0 && w->x2 <= x1 &&
            w->y1 >= y0 && w->y1 <= y1 && w->y2 >= y0 && w->y2 <= y1)
            w->sel = 1;
}

/* ------------------------------------------------------------------ */
/* editing operations                                                 */
/* ------------------------------------------------------------------ */
static void build_stretch(void)
{
    Wire *w;
    Comp *c;
    nstretch = 0;
    free(stretch);
    stretch = NULL;
    for (w = D->wires; w; w = w->next) {
        int e;
        if (w->sel) continue;
        for (e = 0; e < 2; e++) {
            int x = e ? w->x2 : w->x1, y = e ? w->y2 : w->y1, hit = 0, k;
            Wire *o;
            for (c = D->comps; c && !hit; c = c->next) {
                if (!c->sel) continue;
                for (k = 0; k < c->def->npins; k++) {
                    int px, py;
                    comp_pin_pos(c, k, &px, &py);
                    if (px == x && py == y) { hit = 1; break; }
                }
            }
            for (o = D->wires; o && !hit; o = o->next)
                if (o->sel && ((o->x1 == x && o->y1 == y) ||
                               (o->x2 == x && o->y2 == y)))
                    hit = 1;
            if (hit) {
                stretch = realloc(stretch, (nstretch + 1) * sizeof *stretch);
                stretch[nstretch].w = w;
                stretch[nstretch].end = e;
                stretch[nstretch].horiz = w->y1 == w->y2;
                nstretch++;
            }
        }
    }
}

static void apply_delta(int dx, int dy)
{
    Comp *c;
    Wire *w;
    int i;
    if (!dx && !dy) return;
    for (c = D->comps; c; c = c->next)
        if (c->sel) { c->x += dx; c->y += dy; }
    for (w = D->wires; w; w = w->next)
        if (w->sel) { w->x1 += dx; w->y1 += dy; w->x2 += dx; w->y2 += dy; }
    for (i = 0; i < nstretch; i++) {
        if (stretch[i].end) { stretch[i].w->x2 += dx; stretch[i].w->y2 += dy; }
        else { stretch[i].w->x1 += dx; stretch[i].w->y1 += dy; }
    }
}

static void selection_center(int *cx, int *cy)
{
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9;
    Comp *c;
    Wire *w;
    for (c = D->comps; c; c = c->next)
        if (c->sel) {
            if (c->x < x0) x0 = c->x;
            if (c->x > x1) x1 = c->x;
            if (c->y < y0) y0 = c->y;
            if (c->y > y1) y1 = c->y;
        }
    for (w = D->wires; w; w = w->next)
        if (w->sel) {
            if (w->x1 < x0) x0 = w->x1;
            if (w->x2 < x0) x0 = w->x2;
            if (w->x1 > x1) x1 = w->x1;
            if (w->x2 > x1) x1 = w->x2;
            if (w->y1 < y0) y0 = w->y1;
            if (w->y2 < y0) y0 = w->y2;
            if (w->y1 > y1) y1 = w->y1;
            if (w->y2 > y1) y1 = w->y2;
        }
    if (x0 > x1) { *cx = *cy = 0; return; }
    *cx = (int)lrint((x0 + x1) / 2);
    *cy = (int)lrint((y0 + y1) / 2);
}

/* re-route stretched wires that became diagonal as an L shape */
static void orthogonalize_stretch(void)
{
    int i;
    for (i = 0; i < nstretch; i++) {
        Wire *w = stretch[i].w;
        int fx, fy, mx, my, cx, cy;
        if (w->x1 == w->x2 || w->y1 == w->y2) continue;
        if (stretch[i].end) { fx = w->x1; fy = w->y1; mx = w->x2; my = w->y2; }
        else { fx = w->x2; fy = w->y2; mx = w->x1; my = w->y1; }
        if (stretch[i].horiz) { cx = mx; cy = fy; }
        else { cx = fx; cy = my; }
        w->x1 = fx; w->y1 = fy; w->x2 = cx; w->y2 = cy;
        wire_new(cx, cy, mx, my);
    }
    nstretch = 0;
}

static void delete_selected(void)
{
    Comp *c, *cn;
    Wire *w, *wn;
    if (!nselected()) return;
    undo_push();
    for (c = D->comps; c; c = cn) { cn = c->next; if (c->sel) comp_delete(c); }
    for (w = D->wires; w; w = wn) { wn = w->next; if (w->sel) wire_delete(w); }
    design_modified();
    schem_redraw();
}

static void rotate_selected(int mirror)
{
    int cx, cy;
    Comp *c;
    Wire *w;
    if (!nselected()) return;
    undo_push();
    selection_center(&cx, &cy);
    for (c = D->comps; c; c = c->next) {
        int dx, dy;
        if (!c->sel) continue;
        dx = c->x - cx;
        dy = c->y - cy;
        if (mirror) {
            c->x = cx - dx;
            c->rot = (4 - c->rot) & 3;
            c->mir ^= 1;
        } else {
            c->x = cx - dy;
            c->y = cy + dx;
            c->rot = (c->rot + 1) & 3;
        }
    }
    for (w = D->wires; w; w = w->next) {
        if (!w->sel) continue;
        if (mirror) {
            w->x1 = 2 * cx - w->x1;
            w->x2 = 2 * cx - w->x2;
        } else {
            int x1 = w->x1 - cx, y1 = w->y1 - cy, x2 = w->x2 - cx, y2 = w->y2 - cy;
            w->x1 = cx - y1; w->y1 = cy + x1;
            w->x2 = cx - y2; w->y2 = cy + x2;
        }
    }
    design_modified();
    schem_redraw();
}

static void duplicate_selected(void)
{
    Comp *c, *last;
    Wire *w, *lastw;
    for (last = D->comps; last && last->next; last = last->next)
        ;
    for (lastw = D->wires; lastw && lastw->next; lastw = lastw->next)
        ;
    /* copy comps up to the original last one */
    if (last) {
        for (c = D->comps;; c = c->next) {
            if (c->sel) {
                Comp *n = comp_new(c->def, c->x, c->y);
                memcpy(n->val, c->val, sizeof n->val);
                n->rot = c->rot;
                n->mir = c->mir;
                n->disabled = c->disabled;
                n->sel = 2;      /* mark new */
                c->sel = 0;
            }
            if (c == last) break;
        }
    }
    if (lastw) {
        for (w = D->wires;; w = w->next) {
            if (w->sel) {
                Wire *n = wire_new(w->x1, w->y1, w->x2, w->y2);
                n->sel = 2;
                w->sel = 0;
            }
            if (w == lastw) break;
        }
    }
    for (c = D->comps; c; c = c->next) c->sel = c->sel == 2;
    for (w = D->wires; w; w = w->next) w->sel = w->sel == 2;
}

static void start_attach(int copy)
{
    if (!nselected()) return;
    undo_push();
    if (copy) { duplicate_selected(); nstretch = 0; }
    else build_stretch();
    selection_center(&attach_ax, &attach_ay);
    drag_dx = drag_dy = 0;
    mode = M_ATTACH;
    prompt("%s", mode_prompt());
    schem_redraw();
}

void schem_cmd_move(void)
{
    if (!win) return;
    if (nselected()) start_attach(0);
    else schem_set_mode(M_PICK_MOVE);
}

void schem_cmd_copy(void)
{
    if (!win) return;
    if (nselected()) start_attach(1);
    else schem_set_mode(M_PICK_COPY);
}

void schem_cmd_delete(void)
{
    if (!win) return;
    if (nselected()) delete_selected();
    else schem_set_mode(M_PICK_DELETE);
}

/* can be deactivated: the parts of the circuit and the simulation
   controllers (as the "Deactivate" of ADS) */
static int can_deactivate(const Comp *c)
{
    return c->def->kind == CK_NORMAL || c->def->kind == CK_SIM;
}

/* deactivate / activate the selected components (key x): all active ->
   deactivated; else all active again. short (key X): deactivated and
   shorted, or active again if they all were. A controller has no pins:
   "and short" deactivates it */
static void toggle_selected(int shrt)
{
    Comp *c, *one = NULL;
    int n = 0, other = 0, target, allon = 1, allshort = 1;
    for (c = D->comps; c; c = c->next)
        if (c->sel) {
            if (!can_deactivate(c)) { other++; continue; }
            n++;
            one = c;
            if (c->disabled) allon = 0;
            if (c->disabled != 2 && c->def->kind == CK_NORMAL) allshort = 0;
            if (c->def->kind == CK_SIM && !c->disabled) allshort = 0;
        }
    if (!n) {
        if (other) status("ports, grounds, net names, VAR, MSUB, goals and "
                          "text cannot be deactivated");
        return;
    }
    if (shrt) target = allshort ? 0 : 2;
    else target = allon ? 1 : 0;
    undo_push();
    for (c = D->comps; c; c = c->next)
        if (c->sel && can_deactivate(c))
            c->disabled = (target == 2 && c->def->kind == CK_SIM) ? 1 : target;
    if (n == 1)
        status("%s %s", one->name,
               !one->disabled ? "active: simulated again" :
               one->disabled == 2 ? "deactivated and shorted: its pins are "
               "one node in the simulation" :
               "deactivated: not simulated, its pins open, kept on the page");
    else
        status("%d component(s) %s", n, !target ? "active again" :
               target == 2 ? "deactivated and shorted" : "deactivated");
    design_modified();
    schem_redraw();
}

void schem_cmd_toggle(void)
{
    if (!win) return;
    if (nselected()) toggle_selected(0);
    else schem_set_mode(M_PICK_TOGGLE);
}

void schem_cmd_short(void)
{
    if (!win) return;
    if (nselected()) toggle_selected(1);
    else schem_set_mode(M_PICK_SHORT);
}

void schem_cmd_rotate(void)
{
    if (mode == M_INSERT) { ins_rot = (ins_rot + 1) & 3; present(); return; }
    if (nselected()) rotate_selected(0);
    else schem_set_mode(M_PICK_ROTATE);
}

void schem_cmd_mirror(void)
{
    if (mode == M_INSERT) { ins_mir ^= 1; present(); return; }
    rotate_selected(1);
}

void schem_cmd_edit(void)
{
    Comp *c, *one = NULL;
    int n = 0;
    for (c = D->comps; c; c = c->next)
        if (c->sel) { one = c; n++; }
    if (n == 1) dlg_edit_comp(one);
    else schem_set_mode(M_PICK_EDIT);
}

/* hierarchy: open the sub-design of the selected SUB */
void schem_cmd_push(void)
{
    Comp *c, *one = NULL;
    int n = 0;
    for (c = D->comps; c; c = c->next)
        if (c->sel) { one = c; n++; }
    if (n == 1 && hier_is_sub(one)) hier_push_into(one);
    else status("select one SUB component, then Push Into (h)");
}

void schem_cmd_wire(void)
{
    schem_open();
    schem_set_mode(M_WIRE);
}

void schem_insert(const CompDef *def)
{
    if (!def) return;
    schem_open();
    if (ins_def != def) { ins_rot = 0; ins_mir = 0; }
    schem_select_all(0);
    mode = M_INSERT;
    ins_def = def;
    prompt("INSERT %s (%s): click to place, r rotate, m mirror, "
           "Esc/right button = done", def->name, def->descr);
    present();
}

void schem_zoom(double f)
{
    double cxw = wxf(pw / 2), cyw = wyf(ph / 2);
    scale *= f;
    if (scale < 3) scale = 3;
    if (scale > 80) scale = 80;
    vx = cxw - pw / 2 / scale;
    vy = cyw - ph / 2 / scale;
    schem_redraw();
}

static void zoom_at(double f, int px, int py)
{
    double wx = wxf(px), wy = wyf(py);
    scale *= f;
    if (scale < 3) scale = 3;
    if (scale > 80) scale = 80;
    vx = wx - px / scale;
    vy = wy - py / scale;
    schem_redraw();
}

void schem_fit(void)
{
    double x0 = 1e9, y0 = 1e9, x1 = -1e9, y1 = -1e9, s;
    Comp *c;
    Wire *w;
    if (!canvas) return;
    ensure_pixmaps();
    for (c = D->comps; c; c = c->next) {
        double bb[4];
        comp_bbox(c, bb);
        if (bb[0] < x0) x0 = bb[0];
        if (bb[1] - 2 < y0) y0 = bb[1] - 2;
        if (bb[2] + 3 > x1) x1 = bb[2] + 3;
        if (bb[3] + 3 > y1) y1 = bb[3] + 3;
    }
    for (w = D->wires; w; w = w->next) {
        if (w->x1 < x0) x0 = w->x1;
        if (w->x2 < x0) x0 = w->x2;
        if (w->x1 > x1) x1 = w->x1;
        if (w->x2 > x1) x1 = w->x2;
        if (w->y1 < y0) y0 = w->y1;
        if (w->y2 < y0) y0 = w->y2;
        if (w->y1 > y1) y1 = w->y1;
        if (w->y2 > y1) y1 = w->y2;
    }
    if (x0 > x1) { x0 = -20; x1 = 20; y0 = -15; y1 = 15; }
    x0 -= 2; y0 -= 2; x1 += 2; y1 += 2;
    s = pw / (x1 - x0);
    if (ph / (y1 - y0) < s) s = ph / (y1 - y0);
    if (s < 3) s = 3;
    if (s > 30) s = 30;
    scale = s;
    vx = (x0 + x1) / 2 - pw / 2 / scale;
    vy = (y0 + y1) / 2 - ph / 2 / scale;
    schem_redraw();
}

void schem_toggle_grid(void)
{
    grid_on = !grid_on;
    schem_redraw();
}

void schem_set_annotate(int on)
{
    if (on == -1) {
        if (annot_valid) { annot_valid = 0; schem_redraw(); }
        return;
    }
    if (on == 2) { annot_valid = 1; return; }
    annotate = on;
    schem_redraw();
}

void schem_set_shownodes(int on)
{
    shownodes = on;
    schem_redraw();
}

void schem_set_showparams(int on)
{
    showparams = on;
    schem_redraw();
}

/* is x,y a connection point (pin, wire end, or on wire) */
static int is_connection(int x, int y)
{
    return netlist_point_info(x, y) > 0;
}

static void add_wire_to(int x, int y, int finish_on_connect)
{
    int mx = wire_hfirst ? x : wsx, my = wire_hfirst ? wsy : y;
    int sxp = wsx, syp = wsy, connected;
    if (x == wsx && y == wsy) return;
    connected = is_connection(x, y);
    undo_push();
    if (mx != sxp || my != syp) wire_new(sxp, syp, mx, my);
    if (mx != x || my != y) wire_new(mx, my, x, y);
    wsx = x;
    wsy = y;
    design_modified();
    if (finish_on_connect && connected) wire_active = 0;
    prompt("%s", mode_prompt());
    schem_redraw();
}

/* ------------------------------------------------------------------ */
/* events                                                             */
/* ------------------------------------------------------------------ */
static void pick_action(Comp *c, Wire *w)
{
    if (!c && !w) return;
    schem_select_all(0);
    if (c) c->sel = 1;
    if (w) w->sel = 1;
    switch (mode) {
    case M_PICK_DELETE: delete_selected(); mode = M_SELECT; break;
    case M_PICK_MOVE: mode = M_SELECT; start_attach(0); return;
    case M_PICK_COPY: mode = M_SELECT; start_attach(1); return;
    case M_PICK_ROTATE: rotate_selected(0); mode = M_SELECT; break;
    case M_PICK_EDIT:
        mode = M_SELECT;
        if (c) dlg_edit_comp(c);
        break;
    case M_PICK_TOGGLE:
    case M_PICK_SHORT: {
        int sh = mode == M_PICK_SHORT;
        mode = M_SELECT;
        toggle_selected(sh);
        break;
    }
    default: break;
    }
    prompt("%s", mode_prompt());
    schem_redraw();
}

static void button_press(XButtonEvent *ev)
{
    double wx = wxf(ev->x), wy = wyf(ev->y);
    int gx = (int)lrint(wx), gy = (int)lrint(wy);
    int dbl = (ev->time - last_click < 350 && abs(ev->x - last_cx) < 4 &&
               abs(ev->y - last_cy) < 4 && ev->button == 1);
    if (ev->button == 1) {
        last_click = ev->time;
        last_cx = ev->x;
        last_cy = ev->y;
    }
    mdi_raise(win);
    XmProcessTraversal(canvas, XmTRAVERSE_CURRENT);

    if (ev->button == 4) { zoom_at(1.2, ev->x, ev->y); return; }
    if (ev->button == 5) { zoom_at(1 / 1.2, ev->x, ev->y); return; }
    if (ev->button == 2) {
        mode = mode == M_SELECT ? M_PAN : mode;
        press_sx = ev->x; press_sy = ev->y;
        pan_vx = vx; pan_vy = vy;
        if (mode != M_PAN) {   /* pan also while inserting/wiring */
            press_pending = 2;
        }
        return;
    }
    if (ev->button == 3) {
        if (mode == M_ATTACH) { mode = M_SELECT; undo_undo(); }
        else if (mode == M_WIRE && wire_active) wire_active = 0;
        else if (mode != M_SELECT) mode = M_SELECT;
        else {
            Comp *c = hit_comp(wx, wy);
            if (c) { schem_select_all(0); c->sel = 1; schem_redraw(); dlg_edit_comp(c); }
        }
        if (mode != M_INSERT) ins_def = NULL;
        prompt("%s", mode_prompt());
        schem_redraw();
        return;
    }
    switch (mode) {
    case M_INSERT:
        if (ins_def) {
            Comp *c;
            undo_push();
            c = comp_new(ins_def, gx, gy);
            c->rot = ins_rot;
            c->mir = ins_mir;
            design_modified();
            status("placed %s", c->name);
            schem_redraw();
        }
        break;
    case M_WIRE:
        if (!wire_active) {
            wire_active = 1;
            wsx = gx; wsy = gy;
            prompt("%s", mode_prompt());
            present();
        } else if (dbl) {
            wire_active = 0;
            prompt("%s", mode_prompt());
            present();
        } else
            add_wire_to(gx, gy, 1);
        break;
    case M_ATTACH:
        orthogonalize_stretch();
        wires_cleanup();
        mode = M_SELECT;
        design_modified();
        prompt("%s", mode_prompt());
        schem_redraw();
        break;
    case M_PICK_DELETE: case M_PICK_MOVE: case M_PICK_COPY:
    case M_PICK_ROTATE: case M_PICK_EDIT: case M_PICK_TOGGLE:
    case M_PICK_SHORT: {
        Comp *c = hit_comp(wx, wy);
        pick_action(c, c ? NULL : hit_wire(ev->x, ev->y));
        break;
    }
    case M_SELECT: {
        Comp *c = hit_comp(wx, wy);
        Wire *w = c ? NULL : hit_wire(ev->x, ev->y);
        int shift = ev->state & ShiftMask;
        if (dbl && c) { dlg_edit_comp(c); return; }
        if (c || w) {
            int *sel = c ? &c->sel : &w->sel;
            if (shift) *sel = !*sel;
            else if (!*sel) { schem_select_all(0); *sel = 1; }
            press_pending = 1;
            press_sx = ev->x; press_sy = ev->y;
            press_wx = gx; press_wy = gy;
            schem_redraw();
            if (c) status("%s : %s", c->name, c->def->descr);
        } else {
            mode = M_BOX;
            box_add = shift;
            box_x0 = box_x1 = ev->x;
            box_y0 = box_y1 = ev->y;
        }
        break;
    }
    default:
        break;
    }
}

static void motion(XMotionEvent *ev)
{
    double wx = wxf(ev->x), wy = wyf(ev->y);
    int gx = (int)lrint(wx), gy = (int)lrint(wy);
    char buf[64];
    int moved = gx != cur_wx || gy != cur_wy;
    cur_wx = gx; cur_wy = gy; cur_in = 1;
    snprintf(buf, sizeof buf, "x: %d  y: %d", gx, gy);
    if (moved) set_coords(buf);

    if (mode == M_PAN || press_pending == 2) {
        if (ev->state & Button2Mask) {
            vx = pan_vx - (ev->x - press_sx) / scale;
            vy = pan_vy - (ev->y - press_sy) / scale;
            schem_redraw();
        }
        return;
    }
    switch (mode) {
    case M_INSERT:
    case M_WIRE:
        if (moved) present();
        break;
    case M_ATTACH: {
        int dx = gx - attach_ax, dy = gy - attach_ay;
        if (dx != drag_dx || dy != drag_dy) {
            apply_delta(dx - drag_dx, dy - drag_dy);
            drag_dx = dx; drag_dy = dy;
            schem_redraw();
        }
        break;
    }
    case M_BOX:
        box_x1 = ev->x; box_y1 = ev->y;
        present();
        break;
    case M_SELECT:
        if (press_pending == 1 && (ev->state & Button1Mask) &&
            (abs(ev->x - press_sx) > 3 || abs(ev->y - press_sy) > 3)) {
            undo_push();
            build_stretch();
            drag_dx = drag_dy = 0;
            mode = M_DRAGMOVE;
            press_pending = 0;
        }
        break;
    case M_DRAGMOVE: {
        int dx = gx - press_wx, dy = gy - press_wy;
        if (dx != drag_dx || dy != drag_dy) {
            apply_delta(dx - drag_dx, dy - drag_dy);
            drag_dx = dx; drag_dy = dy;
            schem_redraw();
        }
        break;
    }
    default:
        break;
    }
}

static void button_release(XButtonEvent *ev)
{
    if (ev->button == 2) {
        if (mode == M_PAN) mode = M_SELECT;
        press_pending = 0;
        return;
    }
    if (ev->button != 1) return;
    press_pending = 0;
    if (mode == M_DRAGMOVE) {
        mode = M_SELECT;
        orthogonalize_stretch();
        wires_cleanup();
        design_modified();
        schem_redraw();
    } else if (mode == M_BOX) {
        mode = M_SELECT;
        select_box();
        schem_redraw();
    }
}

static void key_press(XKeyEvent *ev)
{
    char buf[8] = "";
    KeySym ks;
    int ctrl = ev->state & ControlMask;
    XLookupString(ev, buf, sizeof buf, &ks, NULL);

    if (ctrl) {
        switch (ks) {
        case XK_z: undo_undo(); return;
        case XK_y: undo_redo(); return;
        case XK_a: schem_select_all(1); return;
        case XK_s: file_save(); return;
        case XK_o: file_open(); return;
        case XK_n: file_new(); return;
        case XK_q: app_quit(); return;
        }
        return;
    }
    switch (ks) {
    case XK_Escape:
        if (mode == M_ATTACH) { mode = M_SELECT; undo_undo(); }
        else if (mode == M_WIRE && wire_active) { wire_active = 0; }
        else if (mode == M_SELECT) schem_select_all(0);
        else mode = M_SELECT;
        if (mode != M_INSERT) ins_def = NULL;
        prompt("%s", mode_prompt());
        schem_redraw();
        return;
    case XK_Delete: case XK_BackSpace: schem_cmd_delete(); return;
    case XK_F5: sim_run(); return;
    case XK_F6: optim_start(); return;
    case XK_F7: monte_start(); return;
    case XK_F8: sweep_start(); return;
    case XK_Return: case XK_KP_Enter:
        if (mode == M_WIRE) { wire_active = 0; present(); }
        else schem_cmd_edit();
        return;
    case XK_Left: vx -= 40 / scale; schem_redraw(); return;
    case XK_Right: vx += 40 / scale; schem_redraw(); return;
    case XK_Up: vy -= 40 / scale; schem_redraw(); return;
    case XK_Down: vy += 40 / scale; schem_redraw(); return;
    case XK_plus: case XK_KP_Add: case XK_equal: schem_zoom(1.25); return;
    case XK_minus: case XK_KP_Subtract: schem_zoom(0.8); return;
    }
    switch (buf[0]) {
    case 'r': schem_cmd_rotate(); break;
    case 'm': schem_cmd_mirror(); break;
    case 'w': schem_set_mode(M_WIRE); break;
    case 'f': schem_fit(); break;
    case 'e': schem_cmd_edit(); break;
    case 'x': schem_cmd_toggle(); break;
    case 'X': schem_cmd_short(); break;
    case 'c': schem_cmd_copy(); break;
    case 'v': schem_cmd_move(); break;
    case 'g': schem_insert(complib_find("GND")); break;
    case 'p': schem_insert(complib_find("PORT")); break;
    case 'n': schem_insert(complib_find("NAME")); break;
    case 't': schem_insert(complib_find("TEXT")); break;
    case 'i': dlg_part_list(); break;
    case 'h': schem_cmd_push(); break;
    case 'u': hier_pop(); break;
    case ' ':
        if (mode == M_WIRE) { wire_hfirst = !wire_hfirst; present(); }
        break;
    }
}

static void canvas_event(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)w; (void)cd; (void)cont;
    switch (ev->type) {
    case ButtonPress: button_press(&ev->xbutton); break;
    case ButtonRelease: button_release(&ev->xbutton); break;
    case MotionNotify: motion(&ev->xmotion); break;
    case KeyPress: key_press(&ev->xkey); break;
    case LeaveNotify: cur_in = 0; present(); break;
    case EnterNotify:
        XmProcessTraversal(canvas, XmTRAVERSE_CURRENT);
        break;
    }
}

static void expose_cb(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cd; (void)cb;
    if (!scene) { schem_redraw(); return; }
    present();
}

static void resize_cb(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cd; (void)cb;
    if (XtIsRealized(canvas)) schem_redraw();
}

/* ------------------------------------------------------------------ */
/* window                                                             */
/* ------------------------------------------------------------------ */
typedef struct { const char *label, *help, *act; } StripDef;

static const StripDef strip[] = {
    { "SL", "SELECT mode", "sel" },
    { "WI", "WIRE: draw wires (w)", "wire" },
    { "RO", "ROTATE selection 90 deg (r)", "rot" },
    { "MI", "MIRROR selection (m)", "mir" },
    { "ED", "EDIT component parameters (e)", "edit" },
    { "MV", "MOVE selection (v)", "move" },
    { "CP", "COPY selection (c)", "copy" },
    { "DL", "DELETE selection (Del)", "del" },
    { "UN", "UNDO (Ctrl+Z)", "undo" },
    { "RE", "REDO (Ctrl+Y)", "redo" },
    { "ZI", "ZOOM IN (+ or wheel)", "zi" },
    { "ZO", "ZOOM OUT (- or wheel)", "zo" },
    { "ZF", "ZOOM FIT (f)", "zf" },
    { "RD", "REDRAW", "rd" },
    { "GR", "GRID on/off", "grid" },
    { "NL", "NETLIST: show generated netlist", "net" },
    { "SM", "SIMULATE with ngspice (F5)", "sim" },
};

static void strip_cb(Widget w, XtPointer cd, XtPointer cb)
{
    const char *a = ((const StripDef *)cd)->act;
    (void)w; (void)cb;
    if (!strcmp(a, "sel")) schem_set_mode(M_SELECT);
    else if (!strcmp(a, "wire")) schem_set_mode(M_WIRE);
    else if (!strcmp(a, "rot")) schem_cmd_rotate();
    else if (!strcmp(a, "mir")) schem_cmd_mirror();
    else if (!strcmp(a, "edit")) schem_cmd_edit();
    else if (!strcmp(a, "move")) schem_cmd_move();
    else if (!strcmp(a, "copy")) schem_cmd_copy();
    else if (!strcmp(a, "del")) schem_cmd_delete();
    else if (!strcmp(a, "undo")) undo_undo();
    else if (!strcmp(a, "redo")) undo_redo();
    else if (!strcmp(a, "zi")) schem_zoom(1.25);
    else if (!strcmp(a, "zo")) schem_zoom(0.8);
    else if (!strcmp(a, "zf")) schem_fit();
    else if (!strcmp(a, "rd")) schem_redraw();
    else if (!strcmp(a, "grid")) schem_toggle_grid();
    else if (!strcmp(a, "net")) {
        char err[256];
        char *n = netlist_generate(sim_tmpdir(), err, sizeof err);
        textwin_show("netlist", "NETLIST", n);
        if (err[0]) status("netlist: %s", err);
        free(n);
    } else if (!strcmp(a, "sim")) sim_run();
}

static void strip_hover(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)w; (void)cont;
    if (ev->type == EnterNotify) status("%s", ((const StripDef *)cd)->help);
}

static void page_close(MdiWin *m, void *d)
{
    (void)d;
    mdi_destroy(m);
    win = NULL;
    canvas = NULL;
    if (scene) {
        XFreePixmap(XtDisplay(toplevel), scene);
        XFreePixmap(XtDisplay(toplevel), back);
        scene = back = 0;
    }
    mode = M_SELECT;
}

void schem_close(void)
{
    if (win) page_close(win, NULL);
}

void schem_open(void)
{
    Widget rc;
    int i, x = 10, y = 10, w = 760, h = 560;
    if (win) {
        if (win->icon) {
            XtDestroyWidget(win->icon);
            win->icon = NULL;
            XtManageChild(win->frame);
        }
        mdi_raise(win);
        return;
    }
    if (D->page_gw > 100) {
        x = D->page_gx; y = D->page_gy; w = D->page_gw; h = D->page_gh;
    }
    win = mdi_create("CIRCUIT PAGE 1", x, y, w, h, page_close, NULL);
    rc = XtVaCreateManagedWidget("strip", xmRowColumnWidgetClass, win->work,
                                 XmNorientation, XmVERTICAL,
                                 XmNpacking, XmPACK_COLUMN,
                                 XmNspacing, 0, XmNmarginWidth, 0,
                                 XmNmarginHeight, 0,
                                 XmNtopAttachment, XmATTACH_FORM,
                                 XmNleftAttachment, XmATTACH_FORM,
                                 XmNbottomAttachment, XmATTACH_FORM, NULL);
    for (i = 0; i < (int)(sizeof strip / sizeof strip[0]); i++) {
        Widget b = XtVaCreateManagedWidget("stripButton",
                                           xmPushButtonWidgetClass, rc,
                                           XmNtraversalOn, False,
                                           XtVaTypedArg, XmNlabelString,
                                           XmRString, strip[i].label, 3, NULL);
        XtAddCallback(b, XmNactivateCallback, strip_cb, (XtPointer)&strip[i]);
        XtAddEventHandler(b, EnterWindowMask, False, strip_hover,
                          (XtPointer)&strip[i]);
    }
    canvas = XtVaCreateManagedWidget("canvas", xmDrawingAreaWidgetClass,
                                     win->work,
                                     XmNtopAttachment, XmATTACH_FORM,
                                     XmNleftAttachment, XmATTACH_WIDGET,
                                     XmNleftWidget, rc, XmNleftOffset, 2,
                                     XmNrightAttachment, XmATTACH_FORM,
                                     XmNbottomAttachment, XmATTACH_FORM,
                                     XmNtraversalOn, True,
                                     XmNshadowThickness, 0,
                                     XmNmarginWidth, 0, XmNmarginHeight, 0,
                                     NULL);
    XtAddCallback(canvas, XmNexposeCallback, expose_cb, NULL);
    XtAddCallback(canvas, XmNresizeCallback, resize_cb, NULL);
    XtAddEventHandler(canvas, ButtonPressMask | ButtonReleaseMask |
                      PointerMotionMask | KeyPressMask | LeaveWindowMask |
                      EnterWindowMask, False, canvas_event, NULL);
    mdi_show(win);
    if (!gc) gc = XCreateGC(XtDisplay(canvas), XtWindow(canvas), 0, NULL);
    schem_update_title();
    schem_redraw();
    prompt("%s", mode_prompt());
}
