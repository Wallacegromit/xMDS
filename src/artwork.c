/*
 * xMDS - artwork.c : artwork (layout) of the microstrip circuit, drawn
 * from the circuit page, and its export as a DXF file
 *
 * Every element of the page that has a physical shape (MLIN, MTEE,
 * MCURVE...) gives a cell: its copper polygons in a local frame and, for
 * each pin, a port: the point of the reference plane, the outward
 * direction of the strip and its width. The cells are then chained
 * through the nets of the page, starting from the element at PORT 1:
 * an element joined to a placed one is turned and moved so that its
 * port lies on the placed port, facing it. Rotation comes from the
 * connections, not from the drawing; only the hand of the bends and
 * curves (which way they turn) comes from the symbol (rotation and
 * mirror on the page). A loop of the circuit (branch-line coupler, ring)
 * closes only if the lengths agree: the gap is reported.
 *
 * Lumped and other components get a footprint: two pads and the body
 * outline for R, C, L (SMD0402 / SMD0603 by their Pkg, 0603 size
 * otherwise), pads at the pins of the symbol for the rest. A pin on the
 * ground net gets a via. A SUB block is laid out from its own design
 * (recursively) and placed as one cell. Parts of the page that are not
 * connected are laid out apart and stacked.
 *
 * Coordinates are in metres, y downwards like the page; the DXF file
 * (AutoCAD R12, readable by every CAD and CAM tool) has y upwards, the
 * origin at the lower left corner of the board outline, in mm (or um,
 * mil, inch). Layers:
 *   METAL   copper (closed polylines)      VIA     vias (circles)
 *   BRIDGE  air bridge of a spiral         PARTS   outline of components
 *   PORTS   reference plane of the PORTs   TEXT    element and port names
 *   BOARD   board outline (layout extent plus a margin)
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <limits.h>
#include <unistd.h>
#include <Xm/Xm.h>
#include <Xm/DrawingA.h>
#include <Xm/RowColumn.h>
#include <Xm/PushB.h>
#include <Xm/PushBG.h>
#include <Xm/Label.h>
#include <Xm/Form.h>
#include "xmds.h"

#define C0    299792458.0
#define DEG   (M_PI / 180.0)
#define MAXDEPTH 8

enum { AW_POLY, AW_LINE, AW_CIRCLE, AW_TEXT };
enum { LY_METAL, LY_VIA, LY_BRIDGE, LY_PARTS, LY_PORTS, LY_TEXT, LY_BOARD,
       NLAYER };

static const struct {
    const char *name;
    int         aci;        /* AutoCAD colour index */
    const char *x11;        /* preview colour       */
} layer[NLAYER] = {
    { "METAL",  1, "#c8402c" },
    { "VIA",    3, "#1c7c1c" },
    { "BRIDGE", 4, "#1c78c8" },
    { "PARTS",  5, "#3838b0" },
    { "PORTS",  6, "#a020a0" },
    { "TEXT",   7, "#202020" },
    { "BOARD",  2, "#a08820" },
};

typedef struct { double x, y; } Pt;

typedef struct {
    int    type, layer, n;
    Pt    *p;           /* POLY / LINE: n points; CIRCLE, TEXT: p[0]  */
    double r;           /* CIRCLE: radius; TEXT: height, < 0 = auto x |r| */
    char  *text;
} Shape;

typedef struct {
    double x, y, dir, w;    /* dir: outward, degrees; w: strip width */
    int    set;
} APort;

typedef struct {
    Shape *s;
    int    ns, cap;
    APort  port[MAXPINS];
    int    nport;
} Cell;

struct Artwork {
    Cell   c;
    double x0, y0, x1, y1;      /* board outline, m, y down */
    int    nelem, ngroup, nwarn, empty;
    double h, er;
    int    msub;
    char  *rep;
    size_t replen, repcap;
};

typedef struct {
    Artwork *a;
    double   h, er;
    int      msub, depth, subwarned;
    char     prefix[128];       /* "X1." inside sub-design X1 */
} Ctx;

/* ------------------------------------------------------------------ */
/* report                                                             */
/* ------------------------------------------------------------------ */
static void rep_add(Artwork *a, const char *fmt, ...)
{
    va_list ap;
    int n;
    for (;;) {
        size_t room = a->repcap - a->replen;
        va_start(ap, fmt);
        n = vsnprintf(a->rep ? a->rep + a->replen : NULL, a->rep ? room : 0,
                      fmt, ap);
        va_end(ap);
        if (a->rep && (size_t)n < room) { a->replen += n; return; }
        a->repcap = (a->repcap + n + 1) * 2;
        a->rep = realloc(a->rep, a->repcap);
    }
}

static void warn(Ctx *x, const char *fmt, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    rep_add(x->a, "warning: %s%s\n", x->prefix, buf);
    x->a->nwarn++;
}

/* ------------------------------------------------------------------ */
/* cells                                                              */
/* ------------------------------------------------------------------ */
static Shape *cell_add(Cell *c, int type, int ly, int n)
{
    Shape *s;
    if (c->ns == c->cap) {
        c->cap = c->cap ? 2 * c->cap : 16;
        c->s = realloc(c->s, c->cap * sizeof *c->s);
    }
    s = &c->s[c->ns++];
    memset(s, 0, sizeof *s);
    s->type = type;
    s->layer = ly;
    s->n = n;
    s->p = calloc(n > 0 ? n : 1, sizeof(Pt));
    return s;
}

static void cell_free(Cell *c)
{
    int i;
    for (i = 0; i < c->ns; i++) {
        free(c->s[i].p);
        free(c->s[i].text);
    }
    free(c->s);
    memset(c, 0, sizeof *c);
}

static void cell_poly(Cell *c, int ly, const Pt *p, int n)
{
    Shape *s = cell_add(c, AW_POLY, ly, n);
    memcpy(s->p, p, n * sizeof *p);
}

static void cell_rect(Cell *c, int ly, double x0, double y0, double x1,
                      double y1)
{
    Pt p[4] = { {x0, y0}, {x1, y0}, {x1, y1}, {x0, y1} };
    cell_poly(c, ly, p, 4);
}

/* rectangle from P along direction dir (deg), length len, width w */
static void cell_orect(Cell *c, int ly, double px, double py, double dir,
                       double len, double w)
{
    double ux = cos(dir * DEG), uy = sin(dir * DEG), nx = -uy, ny = ux;
    Pt p[4];
    p[0].x = px + nx * w / 2;             p[0].y = py + ny * w / 2;
    p[1].x = p[0].x + ux * len;           p[1].y = p[0].y + uy * len;
    p[3].x = px - nx * w / 2;             p[3].y = py - ny * w / 2;
    p[2].x = p[3].x + ux * len;           p[2].y = p[3].y + uy * len;
    cell_poly(c, ly, p, 4);
}

static void cell_circle(Cell *c, int ly, double x, double y, double r)
{
    Shape *s = cell_add(c, AW_CIRCLE, ly, 1);
    s->p[0].x = x;
    s->p[0].y = y;
    s->r = r;
}

static void cell_line(Cell *c, int ly, double x0, double y0, double x1,
                      double y1)
{
    Shape *s = cell_add(c, AW_LINE, ly, 2);
    s->p[0].x = x0; s->p[0].y = y0;
    s->p[1].x = x1; s->p[1].y = y1;
}

static void cell_text(Cell *c, int ly, double x, double y, double h,
                      const char *t)
{
    Shape *s = cell_add(c, AW_TEXT, ly, 1);
    s->p[0].x = x;
    s->p[0].y = y;
    s->r = h;
    s->text = xstrdup(t);
}

static void cell_port(Cell *c, int k, double x, double y, double dir,
                      double w)
{
    if (k < 0 || k >= MAXPINS) return;
    c->port[k].x = x;
    c->port[k].y = y;
    c->port[k].dir = dir;
    c->port[k].w = w;
    c->port[k].set = 1;
    if (k >= c->nport) c->nport = k + 1;
}

/* a strip of width w along the polyline v (miter joins) */
static void cell_path(Cell *c, int ly, const Pt *vin, int nin, double w)
{
    Pt *v = malloc(nin * sizeof *v), *q;
    int n = 0, i;
    for (i = 0; i < nin; i++)
        if (!n || hypot(vin[i].x - v[n - 1].x, vin[i].y - v[n - 1].y) > 1e-12)
            v[n++] = vin[i];
    if (n < 2) { free(v); return; }
    q = malloc(2 * n * sizeof *q);
    for (i = 0; i < n; i++) {
        double mx, my;
        Pt a = v[i > 0 ? i - 1 : 0], b = v[i > 0 ? i : 1];
        double l1 = hypot(b.x - a.x, b.y - a.y);
        double n1x = -(b.y - a.y) / l1, n1y = (b.x - a.x) / l1;
        if (i > 0 && i < n - 1) {
            Pt cc = v[i + 1];
            double l2 = hypot(cc.x - b.x, cc.y - b.y);
            double n2x = -(cc.y - b.y) / l2, n2y = (cc.x - b.x) / l2;
            double d = 1 + n1x * n2x + n1y * n2y;
            if (d < 1e-6) { mx = n1x; my = n1y; }
            else { mx = (n1x + n2x) / d; my = (n1y + n2y) / d; }
        } else {
            mx = n1x;
            my = n1y;
        }
        q[i].x = v[i].x + mx * w / 2;
        q[i].y = v[i].y + my * w / 2;
        q[2 * n - 1 - i].x = v[i].x - mx * w / 2;
        q[2 * n - 1 - i].y = v[i].y - my * w / 2;
    }
    cell_poly(c, ly, q, 2 * n);
    free(q);
    free(v);
}

/* ------------------------------------------------------------------ */
/* placement transform: mirror x (hand of the symbol), rotate, move    */
/* ------------------------------------------------------------------ */
typedef struct { double ox, oy, th; int m; } Xf;

static double norm360(double a)
{
    a = fmod(a, 360.0);
    if (a < 0) a += 360.0;
    a = floor(a * 1e9 + 0.5) / 1e9;
    if (a >= 360.0) a -= 360.0;
    return a;
}

static double cosd(double a)
{
    a = norm360(a);
    if (a == 0) return 1;
    if (a == 90 || a == 270) return 0;
    if (a == 180) return -1;
    return cos(a * DEG);
}

static double sind(double a)
{
    a = norm360(a);
    if (a == 0 || a == 180) return 0;
    if (a == 90) return 1;
    if (a == 270) return -1;
    return sin(a * DEG);
}

static Pt xf_pt(const Xf *t, Pt p)
{
    double x = t->m ? -p.x : p.x, c = cosd(t->th), s = sind(t->th);
    Pt r;
    r.x = t->ox + c * x - s * p.y;
    r.y = t->oy + s * x + c * p.y;
    return r;
}

static double xf_dir(const Xf *t, double a)
{
    return norm360(t->th + (t->m ? 180.0 - a : a));
}

static void cell_merge(Cell *dst, const Cell *src, const Xf *t)
{
    int i, k;
    for (i = 0; i < src->ns; i++) {
        const Shape *s = &src->s[i];
        Shape *d = cell_add(dst, s->type, s->layer, s->n);
        for (k = 0; k < s->n; k++) d->p[k] = xf_pt(t, s->p[k]);
        d->r = s->r;
        if (s->text) d->text = xstrdup(s->text);
    }
}

static int cell_bbox(const Cell *c, double bb[4], int text)
{
    int i, k, any = 0;
    for (i = 0; i < c->ns; i++) {
        const Shape *s = &c->s[i];
        double r = s->type == AW_CIRCLE ? s->r : 0;
        if (s->type == AW_TEXT && !text) continue;
        for (k = 0; k < s->n; k++) {
            if (!any || s->p[k].x - r < bb[0]) bb[0] = s->p[k].x - r;
            if (!any || s->p[k].y - r < bb[1]) bb[1] = s->p[k].y - r;
            if (!any || s->p[k].x + r > bb[2]) bb[2] = s->p[k].x + r;
            if (!any || s->p[k].y + r > bb[3]) bb[3] = s->p[k].y + r;
            any = 1;
        }
    }
    return any;
}

/* ------------------------------------------------------------------ */
/* the elements                                                       */
/* ------------------------------------------------------------------ */
static int bad_value;

static double pv(const Comp *c, const char *p, double def)
{
    double d;
    const char *s = comp_param(c, p);
    if (!s || !*s) return def;
    if (hier_eval(s, &d)) return d;
    bad_value = 1;
    return def;
}

static int geom_bad(Ctx *x, const Comp *c, const char *why)
{
    warn(x, "%s (%s): %s, not drawn", c->name, c->def->name, why);
    return -1;
}

static void need_sub(Ctx *x, const Comp *c)
{
    if (x->msub || x->subwarned) return;
    warn(x, "%s: no MSUB on the page, H=%g mm Er=%g assumed", c->name,
         x->h * 1e3, x->er);
    x->subwarned = 1;
}

static double via_r(double w)
{
    double r = 0.15e-3;
    if (w > 0 && r > 0.4 * w) r = 0.4 * w;
    return r;
}

/* footprint of a component without a microstrip shape */
static int lumped_geom(Ctx *x, const Comp *c, Cell *g)
{
    const CompDef *d = c->def;
    const char *pk = param_index(d, "Pkg") >= 0 ? comp_param(c, "Pkg") : "";
    double s = 0.4e-3, pl = 0.5e-3, pw = 0.5e-3, bl = 0, bw = 0, cx, cy;
    int k, chip = d->npins == 2 && d->pins[0][1] == 0 && d->pins[1][1] == 0 &&
                  d->pins[0][0] == -2 && d->pins[1][0] == 2;
    (void)x;
    if (chip) {
        if (strstr(pk, "0402")) {
            s = 1.5e-3 / 4; pl = 0.5e-3; pw = 0.6e-3; bl = 1.0e-3; bw = 0.5e-3;
        } else {
            s = 2.4e-3 / 4; pl = 0.8e-3; pw = 0.9e-3; bl = 1.6e-3; bw = 0.8e-3;
        }
    }
    cx = (d->bbox[0] + d->bbox[2]) / 2;
    cy = (d->bbox[1] + d->bbox[3]) / 2;
    for (k = 0; k < d->npins; k++) {
        double px = d->pins[k][0] * s, py = d->pins[k][1] * s;
        double dx = d->pins[k][0] - cx, dy = d->pins[k][1] - cy, dir;
        dir = fabs(dx) >= fabs(dy) ? (dx < 0 ? 180 : 0) : (dy < 0 ? 270 : 90);
        cell_port(g, k, px, py, dir, 0);
        cell_orect(g, LY_METAL, px, py, dir + 180, pl, pw);
    }
    if (chip)
        cell_rect(g, LY_PARTS, -bl / 2, -bw / 2, bl / 2, bw / 2);
    else
        cell_rect(g, LY_PARTS, d->bbox[0] * s, d->bbox[1] * s,
                  d->bbox[2] * s, d->bbox[3] * s);
    return 1;
}

/* polygonal spiral: k sides per turn, sides parallel to a regular
   k-gon, apothem decreasing by (W+S)/k at each side; the inner end is
   brought out by an air bridge (layer BRIDGE) to a pad */
static int spiral_geom(Ctx *x, const Comp *c, Cell *g)
{
    const char *shape = comp_param(c, "Shape");
    double n = pv(c, "N", 3), di = pv(c, "Di", 1e-3), w = pv(c, "W", 0.25e-3);
    double s = pv(c, "S", 0.25e-3), p, ain, a0, step;
    int k = 4, tot, j, nv = 0;
    Pt *v, e;
    double ph0 = 180.0, dph;
    if (!strncasecmp(shape, "hex", 3)) k = 6;
    else if (!strncasecmp(shape, "oct", 3)) k = 8;
    else if (!strncasecmp(shape, "cir", 3)) k = 64;
    if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
    if (n <= 0 || di <= 0 || w <= 0 || s <= 0 || n > 100)
        return geom_bad(x, c, "N, Di, W, S must be positive");
    p = w + s;
    tot = (int)lrint(n * k);
    if (tot < 2) tot = 2;
    step = p / k;
    ain = di / 2 + w / 2;
    a0 = ain + (tot - 1) * step;
    dph = 360.0 / k;
    v = malloc((tot + 2) * sizeof *v);
    /* side j: points q with q.n_j = a_j, n_j at angle ph0 + j*dph */
#define SIDE_A(j) (a0 - (j) * step)
#define SIDE_PH(j) (ph0 + (j) * dph)
    for (j = 0; j < tot; j++) {
        /* vertex between side j-1 and side j */
        double a1 = SIDE_A(j - 1), a2 = SIDE_A(j);
        double n1x = cosd(SIDE_PH(j - 1)), n1y = sind(SIDE_PH(j - 1));
        double n2x = cosd(SIDE_PH(j)), n2y = sind(SIDE_PH(j));
        double det = n1x * n2y - n1y * n2x;
        v[nv].x = (a1 * n2y - a2 * n1y) / det;
        v[nv].y = (n1x * a2 - n2x * a1) / det;
        nv++;
    }
    /* inner end: middle of the last side */
    e.x = SIDE_A(tot - 1) * cosd(SIDE_PH(tot - 1));
    e.y = SIDE_A(tot - 1) * sind(SIDE_PH(tot - 1));
    v[nv++] = e;
    cell_path(g, LY_METAL, v, nv, w);
    /* port 1: the outer start, facing back along the first side */
    {
        double tx = v[1].x - v[0].x, ty = v[1].y - v[0].y;
        cell_port(g, 0, v[0].x, v[0].y, norm360(atan2(ty, tx) / DEG + 180),
                  w);
    }
    /* bridge from the inner end straight out over the turns, then pad */
    {
        double ph = SIDE_PH(tot - 1), ux = cosd(ph), uy = sind(ph);
        double ain_e = SIDE_A(tot - 1);
        double rp = a0 + w / 2 + s;         /* inner edge of the pad */
        cell_orect(g, LY_BRIDGE, e.x, e.y, ph, rp + w - ain_e, w * 0.8);
        cell_orect(g, LY_METAL, rp * ux, rp * uy, ph, w, w);
        cell_rect(g, LY_METAL, e.x - w / 2, e.y - w / 2, e.x + w / 2,
                  e.y + w / 2);
        cell_port(g, 1, (rp + w) * ux, (rp + w) * uy, norm360(ph), w);
    }
#undef SIDE_A
#undef SIDE_PH
    free(v);
    return 1;
}

static int sub_geom(Ctx *x, const Comp *c, Cell *g);

/* the cell of one element; 1: drawn, 0: no shape (not physical),
   -1: not drawn (warning given) */
static int elem_geom(Ctx *x, const Comp *c, Cell *g)
{
    const char *nm = c->def->name;
    double h = x->h, er = x->er;

    if (c->def->kind != CK_NORMAL) return 0;
    if (c->def->palette && !strcmp(c->def->palette, "Sources")) return 0;
    if (c->def->parasitic) return 0;        /* simulated only */
    if (hier_is_sub(c)) return sub_geom(x, c, g);
    bad_value = 0;

    if (!strcmp(nm, "MLIN") || !strcmp(nm, "MLOC") || !strcmp(nm, "MLSC") ||
        !strcmp(nm, "TLIN") || !strcmp(nm, "TLOC") || !strcmp(nm, "TLSC")) {
        double w, l;
        if (nm[0] == 'T') {     /* ideal line: the microstrip that makes it */
            double z = pv(c, "Z", 50), e = pv(c, "E", 90), f = pv(c, "F", 1e9);
            double z0, ee;
            if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
            if (z <= 0 || f <= 0 || e <= 0)
                return geom_bad(x, c, "Z, E and F must be positive");
            need_sub(x, c);
            w = microstrip_synth(z, h, er);
            microstrip_analyze(w, h, er, &z0, &ee);
            l = e / 360.0 * C0 / (f * sqrt(ee));
        } else {
            w = pv(c, "W", 0.6e-3);
            l = pv(c, "L", 10e-3);
        }
        if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
        if (w <= 0 || l <= 0) return geom_bad(x, c, "W and L must be positive");
        cell_rect(g, LY_METAL, 0, -w / 2, l, w / 2);
        cell_port(g, 0, 0, 0, 180, w);
        if (c->def->npins > 1) cell_port(g, 1, l, 0, 0, w);
        if (strstr(nm, "SC")) cell_circle(g, LY_VIA, l - w / 2, 0, via_r(w));
        return 1;
    }
    if (!strcmp(nm, "MCLIN")) {
        double w = pv(c, "W", 0.6e-3), s = pv(c, "S", 0.3e-3);
        double l = pv(c, "L", 10e-3), yo = (s + w) / 2;
        if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
        if (w <= 0 || s <= 0 || l <= 0)
            return geom_bad(x, c, "W, S and L must be positive");
        cell_rect(g, LY_METAL, 0, -yo - w / 2, l, -yo + w / 2);
        cell_rect(g, LY_METAL, 0, yo - w / 2, l, yo + w / 2);
        cell_port(g, 0, 0, -yo, 180, w);
        cell_port(g, 1, l, -yo, 0, w);
        cell_port(g, 2, l, yo, 0, w);
        cell_port(g, 3, 0, yo, 180, w);
        return 1;
    }
    if (!strcmp(nm, "MSTEP")) {
        double w1 = pv(c, "W1", 1.2e-3), w2 = pv(c, "W2", 0.6e-3);
        if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
        if (w1 <= 0 || w2 <= 0) return geom_bad(x, c, "W1, W2 must be positive");
        cell_port(g, 0, 0, 0, 180, w1);
        cell_port(g, 1, 0, 0, 0, w2);
        return 1;
    }
    if (!strcmp(nm, "MGAP")) {
        double w1 = pv(c, "W1", 0.6e-3), w2 = pv(c, "W2", 0.6e-3);
        double s = pv(c, "S", 0.1e-3);
        if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
        if (w1 <= 0 || w2 <= 0 || s <= 0)
            return geom_bad(x, c, "W1, W2 and S must be positive");
        cell_port(g, 0, -s / 2, 0, 180, w1);
        cell_port(g, 1, s / 2, 0, 0, w2);
        return 1;
    }
    if (!strcmp(nm, "BEND") || !strcmp(nm, "MBEND")) {
        double w = pv(c, "W", 0.6e-3);
        if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
        if (w <= 0) return geom_bad(x, c, "W must be positive");
        if (nm[0] == 'M') {     /* 50 % miter: the outer half is cut */
            Pt p[3] = { {-w / 2, -w / 2}, {w / 2, w / 2}, {-w / 2, w / 2} };
            cell_poly(g, LY_METAL, p, 3);
        } else
            cell_rect(g, LY_METAL, -w / 2, -w / 2, w / 2, w / 2);
        cell_port(g, 0, -w / 2, 0, 180, w);
        cell_port(g, 1, 0, w / 2, 90, w);
        return 1;
    }
    if (!strcmp(nm, "MCURVE")) {
        double w = pv(c, "W", 0.6e-3), r = pv(c, "Radius", 2e-3);
        double a = pv(c, "Angle", 90), sg = a < 0 ? -1 : 1, aa = fabs(a);
        int n, i;
        Pt *p;
        if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
        if (w <= 0 || r <= w / 2 || aa == 0 || aa > 360)
            return geom_bad(x, c, "need W > 0, Radius > W/2, 0 < |Angle| <= 360");
        n = (int)ceil(aa / 2.0);
        if (n < 4) n = 4;
        p = malloc(2 * (n + 1) * sizeof *p);
        for (i = 0; i <= n; i++) {
            double t = aa * i / n, st = sind(t), ct = cosd(t);
            p[i].x = (r + w / 2) * st;
            p[i].y = sg * r - sg * (r + w / 2) * ct;
            p[2 * n + 1 - i].x = (r - w / 2) * st;
            p[2 * n + 1 - i].y = sg * r - sg * (r - w / 2) * ct;
        }
        cell_poly(g, LY_METAL, p, 2 * (n + 1));
        free(p);
        cell_port(g, 0, 0, 0, 180, w);
        cell_port(g, 1, r * sind(aa), sg * r * (1 - cosd(aa)),
                  norm360(sg * aa), w);
        return 1;
    }
    if (!strcmp(nm, "MEANDER")) {
        double w = pv(c, "W", 0.6e-3), l = pv(c, "L", 5e-3);
        double s = pv(c, "S", 1e-3), nn = pv(c, "N", 5), p = s + w;
        int mit = !strncasecmp(comp_param(c, "Corner"), "mit", 3);
        int n = (int)lrint(nn), k;
        if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
        if (w <= 0 || l <= 0 || s <= 0 || n < 1 || n > 200)
            return geom_bad(x, c, "need W, L, S > 0 and N = 1..200 runs");
        for (k = 0; k < n; k++)
            cell_rect(g, LY_METAL, 0, -k * p - w / 2, l, -k * p + w / 2);
        for (k = 0; k < n - 1; k++) {
            double y0 = -k * p, y1 = y0 - p;
            double xe = (k % 2 == 0) ? l : 0;       /* end of run k     */
            double xo = (k % 2 == 0) ? w : -w;      /* outwards         */
            if (mit) {
                Pt q[4] = { {xe, y0 + w / 2}, {xe + xo, y0 - w / 2},
                            {xe + xo, y1 + w / 2}, {xe, y1 - w / 2} };
                cell_poly(g, LY_METAL, q, 4);
            } else
                cell_rect(g, LY_METAL, xe, y1 - w / 2, xe + xo, y0 + w / 2);
        }
        cell_port(g, 0, 0, 0, 180, w);
        if (n % 2) cell_port(g, 1, l, -(n - 1) * p, 0, w);
        else cell_port(g, 1, 0, -(n - 1) * p, 180, w);
        return 1;
    }
    if (!strcmp(nm, "MTAPER")) {
        double w1 = pv(c, "W1", 1.2e-3), w2 = pv(c, "W2", 0.3e-3);
        double l = pv(c, "L", 10e-3), z1 = 0, z2 = 0, ee;
        int ex = !strncasecmp(comp_param(c, "Shape"), "exp", 3), n, i;
        Pt *p;
        if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
        if (w1 <= 0 || w2 <= 0 || l <= 0)
            return geom_bad(x, c, "W1, W2 and L must be positive");
        n = ex ? 64 : 1;
        if (ex) {
            need_sub(x, c);
            microstrip_analyze(w1, h, er, &z1, &ee);
            microstrip_analyze(w2, h, er, &z2, &ee);
        }
        p = malloc(2 * (n + 1) * sizeof *p);
        for (i = 0; i <= n; i++) {
            double t = (double)i / n, w;
            if (!ex) w = w1 + (w2 - w1) * t;
            else if (i == 0) w = w1;
            else if (i == n) w = w2;
            else w = microstrip_synth(z1 * pow(z2 / z1, t), h, er);
            p[i].x = l * t;
            p[i].y = -w / 2;
            p[2 * n + 1 - i].x = l * t;
            p[2 * n + 1 - i].y = w / 2;
        }
        cell_poly(g, LY_METAL, p, 2 * (n + 1));
        free(p);
        cell_port(g, 0, 0, 0, 180, w1);
        cell_port(g, 1, l, 0, 0, w2);
        return 1;
    }
    if (!strcmp(nm, "MICAP")) {
        double w = pv(c, "W", 0.1e-3), gg = pv(c, "G", 0.1e-3);
        double l = pv(c, "L", 1e-3), nn = pv(c, "N", 8), wt, xr;
        int n = (int)lrint(nn), i;
        if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
        if (w <= 0 || gg <= 0 || l <= 0 || n < 2 || n > 200)
            return geom_bad(x, c, "need W, G, L > 0 and N = 2..200 fingers");
        wt = n * w + (n - 1) * gg;
        xr = w + l + 2 * gg;                    /* left edge of right bar */
        cell_rect(g, LY_METAL, 0, -wt / 2, w, wt / 2);
        cell_rect(g, LY_METAL, xr, -wt / 2, xr + w, wt / 2);
        for (i = 0; i < n; i++) {
            double y0 = -wt / 2 + i * (w + gg);
            if (i % 2 == 0) cell_rect(g, LY_METAL, w, y0, w + l + gg, y0 + w);
            else cell_rect(g, LY_METAL, w + gg, y0, xr, y0 + w);
        }
        cell_port(g, 0, 0, 0, 180, 0);
        cell_port(g, 1, xr + w, 0, 0, 0);
        return 1;
    }
    if (!strcmp(nm, "MTEE")) {
        double w1 = pv(c, "W1", 0.6e-3), w2 = pv(c, "W2", 0.6e-3);
        double w3 = pv(c, "W3", 0.6e-3), wm;
        if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
        if (w1 <= 0 || w2 <= 0 || w3 <= 0)
            return geom_bad(x, c, "W1, W2 and W3 must be positive");
        wm = w1 > w2 ? w1 : w2;
        {
            Pt p[6] = { {-w3 / 2, -w1 / 2}, {0, -w1 / 2}, {0, -w2 / 2},
                        {w3 / 2, -w2 / 2}, {w3 / 2, wm / 2}, {-w3 / 2, wm / 2} };
            cell_poly(g, LY_METAL, p, 6);
        }
        cell_port(g, 0, -w3 / 2, 0, 180, w1);
        cell_port(g, 1, w3 / 2, 0, 0, w2);
        cell_port(g, 2, 0, wm / 2, 90, w3);
        return 1;
    }
    if (!strcmp(nm, "MRSTUB")) {
        double ri = pv(c, "Ri", 0.5e-3), ro = pv(c, "Ro", 5e-3);
        double al = pv(c, "Alpha", 60);
        int n, i;
        Pt *p;
        if (bad_value) return geom_bad(x, c, "a value cannot be evaluated");
        if (ri <= 0 || ro <= ri || al <= 0 || al > 180)
            return geom_bad(x, c, "need 0 < Ri < Ro and 0 < Alpha <= 180");
        n = (int)ceil(al / 2.0);
        if (n < 4) n = 4;
        p = malloc(2 * (n + 1) * sizeof *p);
        for (i = 0; i <= n; i++) {
            double t = -al / 2 + al * i / n;
            p[i].x = -ri + ro * cosd(t);
            p[i].y = ro * sind(t);
            p[2 * n + 1 - i].x = -ri + ri * cosd(t);
            p[2 * n + 1 - i].y = ri * sind(t);
        }
        cell_poly(g, LY_METAL, p, 2 * (n + 1));
        free(p);
        cell_port(g, 0, 0, 0, 180, 0);
        return 1;
    }
    if (!strcmp(nm, "SPIRAL")) return spiral_geom(x, c, g);
    return lumped_geom(x, c, g);
}

/* ------------------------------------------------------------------ */
/* placement of the elements of the current design D                  */
/* ------------------------------------------------------------------ */
typedef struct {
    const Comp *c;
    Cell   g;
    int    net[MAXPINS], gnd[MAXPINS];
    double sdir[MAXPINS];       /* direction of the pin on the page */
    int    placed, group;
    Xf     xf;
} Elem;

typedef struct {
    int    set, cnt, nport, warned;
    double x, y, dir, w;
    int    e, k;                /* the port that set the reference */
} NetRef;

static APort elem_port(const Elem *e, int k)
{
    APort p = e->g.port[k];
    Pt q;
    q.x = p.x;
    q.y = p.y;
    q = xf_pt(&e->xf, q);
    p.x = q.x;
    p.y = q.y;
    p.dir = xf_dir(&e->xf, p.dir);
    return p;
}

static int pin_ok(const Elem *e, int k)
{
    return k < e->g.nport && e->g.port[k].set && e->net[k] >= 0 && !e->gnd[k];
}

/* direction of pin k on the page, from the centre of the symbol */
static double page_dir(const Comp *c, int k)
{
    const CompDef *d = c->def;
    double dx = d->pins[k][0] - (d->bbox[0] + d->bbox[2]) / 2;
    double dy = d->pins[k][1] - (d->bbox[1] + d->bbox[3]) / 2, tx, ty;
    xform_pt(c->rot, c->mir, dx, dy, &tx, &ty);
    if (fabs(tx) >= fabs(ty)) return tx < 0 ? 180 : 0;
    return ty < 0 ? 270 : 90;
}

static void pin_label(const Elem *E, int e, int k, char *out, int n)
{
    snprintf(out, n, "%s pin %d", E[e].c->name, k + 1);
}

/* element e is placed: check its ports against the nets */
static void place_check(Ctx *x, Elem *E, int e, NetRef *nr)
{
    int k;
    for (k = 0; k < E[e].c->def->npins && k < MAXPINS; k++) {
        NetRef *r;
        APort p;
        if (!pin_ok(&E[e], k)) continue;
        r = &nr[E[e].net[k]];
        p = elem_port(&E[e], k);
        if (!r->set) {
            r->set = 1;
            r->x = p.x;
            r->y = p.y;
            r->dir = p.dir;
            r->w = p.w;
            r->e = e;
            r->k = k;
            continue;
        }
        if (r->warned) continue;
        {
            double d = hypot(p.x - r->x, p.y - r->y);
            double da = norm360(p.dir - r->dir - 180.0);
            char a[80], b[80];
            if (da > 180) da = 360 - da;
            pin_label(E, r->e, r->k, a, sizeof a);
            pin_label(E, e, k, b, sizeof b);
            if (d > 1e-7 || (r->cnt == 2 && da > 0.01)) {
                warn(x, "the circuit does not close between %s and %s: gap "
                     "%.4g mm, angle %.3g deg (loop of the circuit, lengths "
                     "to adjust)", a, b, d * 1e3, r->cnt == 2 ? da : 0.0);
                r->warned = 1;
            } else if (r->cnt == 2 && r->w > 0 && p.w > 0 &&
                       fabs(r->w - p.w) > 1e-3 * (r->w > p.w ? r->w : p.w)) {
                warn(x, "width changes from %.4g to %.4g mm between %s and %s "
                     "without a MSTEP", r->w * 1e3, p.w * 1e3, a, b);
                r->warned = 1;
            }
        }
    }
}

/* place element f so that its pin j meets the port p of element e */
static void place_on(Elem *E, int e, int k, int f, int j, const NetRef *r)
{
    APort p = elem_port(&E[e], k), lp = E[f].g.port[j];
    double phi, a;
    Pt q;
    Xf t;
    if (r->cnt == 2) phi = p.dir + 180.0;
    else phi = p.dir + (E[f].sdir[j] - E[e].sdir[k]);
    t.m = E[f].c->mir;
    a = t.m ? 180.0 - lp.dir : lp.dir;
    t.th = norm360(phi - a);
    t.ox = t.oy = 0;
    q.x = lp.x;
    q.y = lp.y;
    q = xf_pt(&t, q);
    t.ox = p.x - q.x;
    t.oy = p.y - q.y;
    E[f].xf = t;
}

static int layout_level(Ctx *x, Cell *out, int top);

/* laid out from its own design file, placed as one cell */
static int sub_geom(Ctx *x, const Comp *c, Cell *g)
{
    char path[PATH_MAX + 100], err[256] = "", bad[NAMELEN] = "";
    PVarList ovr;
    Design *parent = D, *ch;
    const CompDef *d;
    Ctx y;
    int i, ok = 0, ns;
    char **sn;
    double *sv;
    FILE *f;
    char *buf;
    long len;
    Comp *cc;

    if (x->depth >= MAXDEPTH) return geom_bad(x, c, "hierarchy too deep");
    if (!*comp_param(c, "File")) return geom_bad(x, c, "no sub-design file");
    d = hier_def_for(comp_param(c, "File"), D->filename, path, sizeof path);
    if (!d) return geom_bad(x, c, "cannot find the sub-design");
    if (!netlist_sub_overrides(c, &ovr, err, sizeof err))
        return geom_bad(x, c, err);
    f = fopen(path, "r");
    if (!f) return geom_bad(x, c, "cannot read the sub-design");
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc(len + 1);
    len = (long)fread(buf, 1, len, f);
    buf[len] = 0;
    fclose(f);

    ns = hier_scope_count();
    sn = calloc(ns + 1, sizeof *sn);
    sv = calloc(ns + 1, sizeof *sv);
    for (i = 0; i < ns; i++) {
        const char *nm;
        hier_scope_item(i, &nm, &sv[i]);
        sn[i] = xstrdup(nm);
    }
    y = *x;
    y.depth++;
    {
        char pf[sizeof x->prefix + NAMELEN + 2];
        snprintf(pf, sizeof pf, "%s%s.", x->prefix, c->name);
        strlcpy0(y.prefix, pf, sizeof y.prefix);
    }

    ch = calloc(1, sizeof *ch);
    strlcpy0(ch->filename, path, sizeof ch->filename);
    strcpy(ch->title, "sub");
    D = ch;
    if (!design_parse(buf, 0, err, sizeof err))
        geom_bad(x, c, err);
    else {
        hier_resolve_all();
        if (!hier_scope_from_design(&ovr, bad, sizeof bad)) {
            char m[NAMELEN + 64];
            snprintf(m, sizeof m, "cannot evaluate the variable %s", bad);
            geom_bad(x, c, m);
        } else {
            for (cc = D->comps; cc; cc = cc->next)
                if (cc->def->kind == CK_MSUB) {
                    double v;
                    if (hier_eval(comp_param(cc, "H"), &v)) y.h = v;
                    if (hier_eval(comp_param(cc, "Er"), &v)) y.er = v;
                    y.msub = 1;
                    break;
                }
            ok = layout_level(&y, g, 0);
        }
    }
    x->subwarned = y.subwarned;
    design_free_lists();
    free(ch);
    D = parent;
    free(buf);
    hier_scope_clear();
    for (i = 0; i < ns; i++) {
        hier_scope_set(sn[i], sv[i]);
        free(sn[i]);
    }
    free(sn);
    free(sv);
    if (!ok) return -1;
    for (i = 0; i < c->def->npins && i < MAXPINS; i++)
        if (!g->port[i].set) {
            warn(x, "%s: port %d of %s is not on a drawn element", c->name,
                 i + 1, comp_param(c, "File"));
            cell_port(g, i, 0, 0, 180, 0);
        }
    return 1;
}

static int layout_level(Ctx *x, Cell *out, int top)
{
    Comp *c;
    Elem *E;
    NetRef *nr;
    int ncomp = 0, ne = 0, i, k, maxnet = 0, group = 0, *q, qh, qt, *nd;
    double ycur = 0, gap = 2e-3;

    for (c = D->comps; c; c = c->next) ncomp++;
    E = calloc(ncomp + 1, sizeof *E);
    for (c = D->comps; c; c = c->next) {
        int r = elem_geom(x, c, &E[ne].g);
        if (r <= 0) { cell_free(&E[ne].g); continue; }
        E[ne].c = c;
        for (k = 0; k < c->def->npins && k < MAXPINS; k++)
            E[ne].sdir[k] = page_dir(c, k);
        ne++;
    }
    /* nets, once the sub-designs are done */
    netlist_nets();
    for (i = 0; i < ne; i++)
        for (k = 0; k < MAXPINS; k++) {
            E[i].net[k] = -1;
            if (k >= E[i].c->def->npins) continue;
            E[i].net[k] = netlist_pin_net(E[i].c, k);
            E[i].gnd[k] = netlist_net_gnd(E[i].net[k]);
            if (E[i].net[k] > maxnet) maxnet = E[i].net[k];
        }
    for (c = D->comps; c; c = c->next)
        if (c->def->kind == CK_PORT) {
            int n = netlist_pin_net(c, 0);
            if (n > maxnet) maxnet = n;
        }
    /* connections of each net: drawn pins, and PORTs (a feed line) */
    nr = calloc(maxnet + 1, sizeof *nr);
    nd = calloc(maxnet + 1, sizeof *nd);
    for (i = 0; i < ne; i++)
        for (k = 0; k < MAXPINS; k++)
            if (pin_ok(&E[i], k)) {
                nr[E[i].net[k]].cnt++;
                if (E[i].g.port[k].w > 0) nd[E[i].net[k]]++;
            }
    for (c = D->comps; c; c = c->next)
        if (c->def->kind == CK_PORT) {
            nr[netlist_pin_net(c, 0)].cnt++;
            nr[netlist_pin_net(c, 0)].nport++;
        }
    for (i = 0; i <= maxnet; i++)
        if (nr[i].cnt > 2 && nd[i] > 1) {
            char m[64] = "";
            int e2, k2, nn = 0;
            for (e2 = 0; e2 < ne; e2++)
                for (k2 = 0; k2 < MAXPINS; k2++)
                    if (pin_ok(&E[e2], k2) && E[e2].net[k2] == i && nn < 3) {
                        size_t L = strlen(m);
                        snprintf(m + L, sizeof m - L, "%s%s", nn ? ", " : "",
                                 E[e2].c->name);
                        nn++;
                    }
            warn(x, "%s%s%s meet on one net without a MTEE: drawn at one "
                 "point, in the directions of the page", m,
                 nr[i].cnt - nr[i].nport > 3 ? "..." : "",
                 nr[i].nport ? " and a PORT" : "");
        }

    /* chain the elements, group after group */
    q = calloc(ne + 1, sizeof *q);
    for (;;) {
        int a = -1, best = INT_MAX;
        for (c = D->comps; c; c = c->next) {
            int num, n;
            if (c->def->kind != CK_PORT) continue;
            num = atoi(comp_param(c, "Num"));
            n = netlist_pin_net(c, 0);
            if (num >= best) continue;
            for (i = 0; i < ne; i++) {
                if (E[i].placed) continue;
                for (k = 0; k < MAXPINS; k++)
                    if (pin_ok(&E[i], k) && E[i].net[k] == n) break;
                if (k < MAXPINS) { a = i; best = num; break; }
            }
        }
        if (a < 0)
            for (i = 0; i < ne; i++)
                if (!E[i].placed) { a = i; break; }
        if (a < 0) break;
        E[a].xf.ox = E[a].xf.oy = 0;
        E[a].xf.th = E[a].c->rot * 90.0;
        E[a].xf.m = E[a].c->mir;
        E[a].placed = 1;
        E[a].group = group;
        place_check(x, E, a, nr);
        qh = qt = 0;
        q[qt++] = a;
        while (qh < qt) {
            int e = q[qh++];
            for (k = 0; k < MAXPINS; k++) {
                int f, j;
                if (!pin_ok(&E[e], k)) continue;
                for (f = 0; f < ne; f++) {
                    if (E[f].placed) continue;
                    for (j = 0; j < MAXPINS; j++)
                        if (pin_ok(&E[f], j) && E[f].net[j] == E[e].net[k])
                            break;
                    if (j == MAXPINS) continue;
                    place_on(E, e, k, f, j, &nr[E[e].net[k]]);
                    E[f].placed = 1;
                    E[f].group = group;
                    place_check(x, E, f, nr);
                    q[qt++] = f;
                }
            }
        }
        /* the group below the previous ones */
        {
            Cell tmp;
            double bb[4], dx, dy;
            memset(&tmp, 0, sizeof tmp);
            for (i = 0; i < ne; i++)
                if (E[i].group == group && E[i].placed)
                    cell_merge(&tmp, &E[i].g, &E[i].xf);
            if (!cell_bbox(&tmp, bb, 0)) {
                APort p = elem_port(&E[a], 0);
                bb[0] = bb[2] = p.x;
                bb[1] = bb[3] = p.y;
            }
            cell_free(&tmp);
            dx = group ? -bb[0] : 0;
            dy = group ? ycur - bb[1] : 0;
            if (!group) ycur = bb[3] + gap;
            else ycur += bb[3] - bb[1] + gap;
            for (i = 0; i < ne; i++)
                if (E[i].group == group && E[i].placed) {
                    E[i].xf.ox += dx;
                    E[i].xf.oy += dy;
                }
        }
        group++;
    }
    /* the first group too goes to the left edge of the others */
    if (group > 1) {
        double minx = 0;
        int any = 0;
        Cell tmp;
        double bb[4];
        memset(&tmp, 0, sizeof tmp);
        for (i = 0; i < ne; i++)
            if (E[i].group == 0) cell_merge(&tmp, &E[i].g, &E[i].xf);
        if (cell_bbox(&tmp, bb, 0)) { minx = bb[0]; any = 1; }
        cell_free(&tmp);
        if (any)
            for (i = 0; i < ne; i++)
                if (E[i].group == 0) E[i].xf.ox -= minx;
    }

    /* the copper, vias, names */
    for (i = 0; i < ne; i++) {
        double bb[4];
        Cell tmp;
        cell_merge(out, &E[i].g, &E[i].xf);
        for (k = 0; k < E[i].c->def->npins && k < MAXPINS; k++)
            if (k < E[i].g.nport && E[i].g.port[k].set && E[i].gnd[k]) {
                APort p = elem_port(&E[i], k);
                cell_circle(out, LY_VIA, p.x, p.y, via_r(p.w));
            }
        memset(&tmp, 0, sizeof tmp);
        cell_merge(&tmp, &E[i].g, &E[i].xf);
        if (!hier_is_sub(E[i].c) && cell_bbox(&tmp, bb, 0)) {
            char nm[200];
            snprintf(nm, sizeof nm, "%s%s", x->prefix, E[i].c->name);
            cell_text(out, LY_TEXT, (bb[0] + bb[2]) / 2, (bb[1] + bb[3]) / 2,
                      -1, nm);
        }
        cell_free(&tmp);
    }

    /* PORTs: the ports of the cell; at the top, their marks */
    for (c = D->comps; c; c = c->next) {
        int num, n, e2 = -1, k2 = 0;
        APort p;
        if (c->def->kind != CK_PORT) continue;
        num = atoi(comp_param(c, "Num"));
        n = netlist_pin_net(c, 0);
        for (i = 0; i < ne; i++)
            for (k = 0; k < MAXPINS; k++)
                if (pin_ok(&E[i], k) && E[i].net[k] == n &&
                    (e2 < 0 || (E[i].g.port[k].w > 0 &&
                                E[e2].g.port[k2].w <= 0))) {
                    e2 = i;
                    k2 = k;
                }
        if (e2 < 0) {
            if (top)
                warn(x, "%s (port %d) is not connected to a drawn element",
                     c->name, num);
            continue;
        }
        p = elem_port(&E[e2], k2);
        if (!top) {
            if (num >= 1 && num <= MAXPINS)
                cell_port(out, num - 1, p.x, p.y, p.dir, p.w);
            continue;
        }
        {
            double w = p.w > 0 ? p.w : 0.5e-3, e = w * 0.3 + 0.1e-3;
            double ux = cosd(p.dir), uy = sind(p.dir), nx = -uy, ny = ux;
            char lb[16];
            cell_line(out, LY_PORTS, p.x + nx * (w / 2 + e), p.y + ny * (w / 2 + e),
                      p.x - nx * (w / 2 + e), p.y - ny * (w / 2 + e));
            cell_line(out, LY_PORTS, p.x, p.y, p.x + ux * w, p.y + uy * w);
            snprintf(lb, sizeof lb, "P%d", num);
            cell_text(out, LY_PORTS, p.x + ux * 2 * w, p.y + uy * 2 * w, -1.5,
                      lb);
        }
    }
    x->a->nelem += ne;
    if (top) x->a->ngroup = group;
    for (i = 0; i < ne; i++) cell_free(&E[i].g);
    free(E);
    free(nr);
    free(nd);
    free(q);
    return 1;
}

/* ------------------------------------------------------------------ */
/* public                                                             */
/* ------------------------------------------------------------------ */
Artwork *artwork_build(char *err, int errlen)
{
    Artwork *a = calloc(1, sizeof *a);
    Ctx x;
    Comp *c;
    char bad[NAMELEN] = "";
    double bb[4], size, th, m;
    int i;

    err[0] = 0;
    memset(&x, 0, sizeof x);
    x.a = a;
    x.h = 0.635e-3;
    x.er = 9.8;
    hier_scope_from_design(NULL, bad, sizeof bad);
    hier_resolve_all();
    for (c = D->comps; c; c = c->next)
        if (c->def->kind == CK_MSUB) {
            double v;
            if (hier_eval(comp_param(c, "H"), &v)) x.h = v;
            if (hier_eval(comp_param(c, "Er"), &v)) x.er = v;
            x.msub = 1;
            break;
        }
    a->h = x.h;
    a->er = x.er;
    a->msub = x.msub;
    layout_level(&x, &a->c, 1);
    if (!cell_bbox(&a->c, bb, 0)) {
        a->empty = 1;
        snprintf(err, errlen, "nothing to draw: the page has no microstrip "
                 "or other physical element");
        bb[0] = bb[1] = 0;
        bb[2] = bb[3] = 1e-3;
    }
    /* text heights, board outline */
    size = fmax(bb[2] - bb[0], bb[3] - bb[1]);
    th = size / 80;
    if (th < 0.15e-3) th = 0.15e-3;
    if (th > 1.5e-3) th = 1.5e-3;
    for (i = 0; i < a->c.ns; i++)
        if (a->c.s[i].type == AW_TEXT && a->c.s[i].r < 0)
            a->c.s[i].r = -a->c.s[i].r * th;
    m = size * 0.05;
    if (m < 1e-3) m = 1e-3;
    a->x0 = bb[0] - m;
    a->y0 = bb[1] - m;
    a->x1 = bb[2] + m;
    a->y1 = bb[3] + m;
    if (!a->empty) {
        Shape *s = cell_add(&a->c, AW_LINE, LY_BOARD, 5);
        s->p[0].x = a->x0; s->p[0].y = a->y0;
        s->p[1].x = a->x1; s->p[1].y = a->y0;
        s->p[2].x = a->x1; s->p[2].y = a->y1;
        s->p[3].x = a->x0; s->p[3].y = a->y1;
        s->p[4] = s->p[0];
    }
    /* the report: summary first */
    {
        char *w = a->rep;
        size_t wl = a->replen;
        a->rep = NULL;
        a->replen = a->repcap = 0;
        rep_add(a, "ARTWORK of %s\n\n", D->filename[0] ? D->filename
                : "(unsaved design)");
        rep_add(a, "substrate: H = %g mm, Er = %g%s\n", a->h * 1e3, a->er,
                a->msub ? "" : " (no MSUB: default)");
        rep_add(a, "%d element%s drawn, %d separate part%s\n", a->nelem,
                a->nelem == 1 ? "" : "s", a->ngroup, a->ngroup == 1 ? "" : "s");
        if (!a->empty)
            rep_add(a, "board outline %.3f x %.3f mm (layout plus a margin "
                    "of %.3g mm)\n", (a->x1 - a->x0) * 1e3,
                    (a->y1 - a->y0) * 1e3, m * 1e3);
        rep_add(a, "\n%s", a->nwarn ? "" : "no warning\n");
        if (w) rep_add(a, "%.*s", (int)wl, w);
        free(w);
    }
    return a;
}

void artwork_free(Artwork *a)
{
    if (!a) return;
    cell_free(&a->c);
    free(a->rep);
    free(a);
}

const char *artwork_report(const Artwork *a) { return a->rep ? a->rep : ""; }
int artwork_nwarn(const Artwork *a) { return a->nwarn; }

/* ------------------------------------------------------------------ */
/* DXF (AutoCAD R12, AC1009)                                          */
/* ------------------------------------------------------------------ */
static double unit_factor(const char *u)
{
    if (!u || !*u || !strcasecmp(u, "mm")) return 1e3;
    if (!strcasecmp(u, "um")) return 1e6;
    if (!strcasecmp(u, "mil")) return 1.0 / 25.4e-6;
    if (!strcasecmp(u, "inch") || !strcasecmp(u, "in")) return 1.0 / 0.0254;
    if (!strcasecmp(u, "cm")) return 1e2;
    return 0;
}

int artwork_write_dxf(const Artwork *a, const char *fname, const char *unit,
                      int names, char *err, int errlen)
{
    double f = unit_factor(unit);
    FILE *o;
    int i, k;
#define X(v) (((v) - a->x0) * f)
#define Y(v) ((a->y1 - (v)) * f)

    err[0] = 0;
    if (f == 0) {
        snprintf(err, errlen, "unknown unit %s (mm, um, mil, inch)", unit);
        return 0;
    }
    if (a->empty) {
        snprintf(err, errlen, "nothing to draw");
        return 0;
    }
    o = fopen(fname, "w");
    if (!o) {
        snprintf(err, errlen, "cannot write %s", fname);
        return 0;
    }
    fprintf(o, "999\nxMDS %s artwork, unit %s\n", XMDS_VERSION,
            unit && *unit ? unit : "mm");
    fprintf(o, "0\nSECTION\n2\nHEADER\n9\n$ACADVER\n1\nAC1009\n");
    fprintf(o, "9\n$INSBASE\n10\n0.0\n20\n0.0\n30\n0.0\n");
    fprintf(o, "9\n$EXTMIN\n10\n0.0\n20\n0.0\n30\n0.0\n");
    fprintf(o, "9\n$EXTMAX\n10\n%.6f\n20\n%.6f\n30\n0.0\n", X(a->x1),
            Y(a->y0));
    fprintf(o, "9\n$LIMMIN\n10\n0.0\n20\n0.0\n");
    fprintf(o, "9\n$LIMMAX\n10\n%.6f\n20\n%.6f\n", X(a->x1), Y(a->y0));
    fprintf(o, "9\n$LUNITS\n70\n2\n9\n$LUPREC\n70\n4\n0\nENDSEC\n");
    fprintf(o, "0\nSECTION\n2\nTABLES\n");
    fprintf(o, "0\nTABLE\n2\nLTYPE\n70\n1\n0\nLTYPE\n2\nCONTINUOUS\n70\n64\n"
            "3\nSolid line\n72\n65\n73\n0\n40\n0.0\n0\nENDTAB\n");
    fprintf(o, "0\nTABLE\n2\nLAYER\n70\n%d\n", NLAYER);
    for (i = 0; i < NLAYER; i++)
        fprintf(o, "0\nLAYER\n2\n%s\n70\n0\n62\n%d\n6\nCONTINUOUS\n",
                layer[i].name, layer[i].aci);
    fprintf(o, "0\nENDTAB\n0\nENDSEC\n");
    fprintf(o, "0\nSECTION\n2\nBLOCKS\n0\nENDSEC\n");
    fprintf(o, "0\nSECTION\n2\nENTITIES\n");
    for (i = 0; i < a->c.ns; i++) {
        const Shape *s = &a->c.s[i];
        const char *ln = layer[s->layer].name;
        switch (s->type) {
        case AW_POLY:
        case AW_LINE:
            fprintf(o, "0\nPOLYLINE\n8\n%s\n66\n1\n10\n0.0\n20\n0.0\n30\n0.0\n"
                    "70\n%d\n", ln, s->type == AW_POLY ? 1 : 0);
            for (k = 0; k < s->n; k++)
                fprintf(o, "0\nVERTEX\n8\n%s\n10\n%.6f\n20\n%.6f\n30\n0.0\n",
                        ln, X(s->p[k].x), Y(s->p[k].y));
            fprintf(o, "0\nSEQEND\n8\n%s\n", ln);
            break;
        case AW_CIRCLE:
            fprintf(o, "0\nCIRCLE\n8\n%s\n10\n%.6f\n20\n%.6f\n30\n0.0\n"
                    "40\n%.6f\n", ln, X(s->p[0].x), Y(s->p[0].y), s->r * f);
            break;
        case AW_TEXT:
            if (!names && s->layer == LY_TEXT) break;
            fprintf(o, "0\nTEXT\n8\n%s\n10\n%.6f\n20\n%.6f\n30\n0.0\n40\n%.6f\n"
                    "1\n%s\n72\n4\n11\n%.6f\n21\n%.6f\n31\n0.0\n", ln,
                    X(s->p[0].x), Y(s->p[0].y), s->r * f, s->text,
                    X(s->p[0].x), Y(s->p[0].y));
            break;
        }
    }
    fprintf(o, "0\nENDSEC\n0\nEOF\n");
#undef X
#undef Y
    if (fclose(o) != 0) {
        snprintf(err, errlen, "cannot write %s", fname);
        return 0;
    }
    return 1;
}

/* xmds -dxf design.dsn out.dxf [mm|um|mil|inch] [-nonames] */
int artwork_main(int argc, char **argv)
{
    char err[256];
    const char *unit = "mm";
    int names = 1, i;
    Artwork *a;
    if (argc < 4) {
        fprintf(stderr, "usage: xmds -dxf design.dsn out.dxf [mm|um|mil|inch] "
                "[-nonames]\n");
        return 1;
    }
    for (i = 4; i < argc; i++) {
        if (!strcmp(argv[i], "-nonames")) names = 0;
        else if (unit_factor(argv[i]) != 0) unit = argv[i];
        else {
            fprintf(stderr, "xmds: unknown option %s\n", argv[i]);
            return 1;
        }
    }
    complib_init();
    if (!design_load(argv[2])) {
        fprintf(stderr, "xmds: cannot load %s\n", argv[2]);
        return 1;
    }
    a = artwork_build(err, sizeof err);
    fputs(artwork_report(a), stderr);
    if (err[0]) {
        fprintf(stderr, "xmds: %s\n", err);
        artwork_free(a);
        return 2;
    }
    if (!artwork_write_dxf(a, argv[3], unit, names, err, sizeof err)) {
        fprintf(stderr, "xmds: %s\n", err);
        artwork_free(a);
        return 2;
    }
    fprintf(stderr, "artwork written to %s (%s)\n", argv[3], unit);
    artwork_free(a);
    return 0;
}

/* ------------------------------------------------------------------ */
/* the ARTWORK window                                                 */
/* ------------------------------------------------------------------ */
static struct {
    MdiWin  *win;
    Widget   canvas, info;
    Artwork *a;
    GC       gc;
    double   sc, ox, oy;        /* pixel = (m - o) * sc */
    int      fitted, drag, mx, my;
    double   dox, doy;
    int      unit;              /* index in units[]     */
} AW;

static const char *units[] = { "mm", "um", "mil", "inch" };

static void aw_fit(void)
{
    Dimension w, h;
    double sx, sy;
    if (!AW.a || !AW.canvas) return;
    XtVaGetValues(AW.canvas, XmNwidth, &w, XmNheight, &h, NULL);
    if (w < 20 || h < 20) return;
    sx = (w - 20) / (AW.a->x1 - AW.a->x0);
    sy = (h - 20) / (AW.a->y1 - AW.a->y0);
    AW.sc = sx < sy ? sx : sy;
    AW.ox = (AW.a->x0 + AW.a->x1) / 2 - w / 2.0 / AW.sc;
    AW.oy = (AW.a->y0 + AW.a->y1) / 2 - h / 2.0 / AW.sc;
    AW.fitted = 1;
}

static short clampc(double v)
{
    if (v > 30000) return 30000;
    if (v < -30000) return -30000;
    return (short)lrint(v);
}

static void aw_draw(void)
{
    Display *dpy;
    Window win;
    int pass, i, k;
    XPoint *xp = NULL;
    int nxp = 0;
    unsigned long col[NLAYER];
    XFontStruct *fs = ui_font();

    if (!AW.canvas || !XtIsRealized(AW.canvas)) return;
    dpy = XtDisplay(AW.canvas);
    win = XtWindow(AW.canvas);
    if (!AW.gc) AW.gc = XCreateGC(dpy, win, 0, NULL);
    XClearWindow(dpy, win);
    if (!AW.a) return;
    if (!AW.fitted) aw_fit();
    for (i = 0; i < NLAYER; i++) col[i] = color(layer[i].x11);
    XSetFont(dpy, AW.gc, fs->fid);
    /* board and copper first, then the rest on top */
    for (pass = 0; pass < 3; pass++)
        for (i = 0; i < AW.a->c.ns; i++) {
            const Shape *s = &AW.a->c.s[i];
            int ly = s->layer;
            if ((pass == 0) != (ly == LY_BOARD || ly == LY_METAL)) continue;
            if (pass == 2 && s->type != AW_TEXT) continue;
            if (pass == 1 && s->type == AW_TEXT) continue;
            XSetForeground(dpy, AW.gc, col[ly]);
            XSetLineAttributes(dpy, AW.gc, ly == LY_BRIDGE ? 2 : 1, LineSolid,
                               CapButt, JoinMiter);
            if (s->n > nxp) {
                nxp = s->n + 16;
                xp = realloc(xp, nxp * sizeof *xp);
            }
            for (k = 0; k < s->n; k++) {
                xp[k].x = clampc((s->p[k].x - AW.ox) * AW.sc);
                xp[k].y = clampc((s->p[k].y - AW.oy) * AW.sc);
            }
            switch (s->type) {
            case AW_POLY:
                if (ly == LY_METAL)
                    XFillPolygon(dpy, win, AW.gc, xp, s->n, Complex,
                                 CoordModeOrigin);
                else {
                    XDrawLines(dpy, win, AW.gc, xp, s->n, CoordModeOrigin);
                    XDrawLine(dpy, win, AW.gc, xp[s->n - 1].x, xp[s->n - 1].y,
                              xp[0].x, xp[0].y);
                }
                break;
            case AW_LINE:
                XDrawLines(dpy, win, AW.gc, xp, s->n, CoordModeOrigin);
                break;
            case AW_CIRCLE: {
                int r = (int)lrint(s->r * AW.sc);
                if (r < 1) r = 1;
                XFillArc(dpy, win, AW.gc, xp[0].x - r, xp[0].y - r, 2 * r,
                         2 * r, 0, 360 * 64);
                break;
            }
            case AW_TEXT: {
                int L = (int)strlen(s->text);
                int tw = XTextWidth(fs, s->text, L);
                /* only when the text fits its size on the artwork */
                if (s->r * AW.sc * 1.6 < fs->ascent && s->layer == LY_TEXT)
                    break;
                XDrawString(dpy, win, AW.gc, xp[0].x - tw / 2,
                            xp[0].y + (fs->ascent - fs->descent) / 2, s->text,
                            L);
                break;
            }
            }
        }
    free(xp);
}

static void aw_info(void)
{
    char buf[256];
    if (!AW.info) return;
    if (!AW.a) snprintf(buf, sizeof buf, " ");
    else if (AW.a->empty) snprintf(buf, sizeof buf, "nothing to draw");
    else
        snprintf(buf, sizeof buf, "%d elements  %.2f x %.2f mm  %d warning%s",
                 AW.a->nelem, (AW.a->x1 - AW.a->x0) * 1e3,
                 (AW.a->y1 - AW.a->y0) * 1e3, AW.a->nwarn,
                 AW.a->nwarn == 1 ? "" : "s");
    XtVaSetValues(AW.info, XtVaTypedArg, XmNlabelString, XmRString, buf,
                  (int)strlen(buf) + 1, NULL);
}

static void aw_rebuild(void)
{
    char err[256];
    artwork_free(AW.a);
    AW.a = artwork_build(err, sizeof err);
    AW.fitted = 0;
    aw_info();
    if (err[0]) status("artwork: %s", err);
    else if (AW.a->nwarn)
        status("artwork: %d warning%s, see REPORT", AW.a->nwarn,
               AW.a->nwarn == 1 ? "" : "s");
    else
        status("artwork: %d elements drawn", AW.a->nelem);
    aw_draw();
}

static void aw_expose(Widget w, XtPointer cd, XtPointer cb)
{
    XmDrawingAreaCallbackStruct *cs = cb;
    (void)w; (void)cd;
    if (cs && cs->event && cs->event->type == Expose &&
        cs->event->xexpose.count > 0)
        return;
    aw_draw();
}

static void aw_resize(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cd; (void)cb;
    AW.fitted = 0;
    aw_draw();
}

static void aw_event(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    (void)w; (void)cd; (void)cont;
    if (!AW.a) return;
    if (ev->type == ButtonPress) {
        int b = ev->xbutton.button;
        if (b == 4 || b == 5) {         /* wheel: zoom at the pointer */
            double f = b == 4 ? 1.25 : 0.8;
            double mx = AW.ox + ev->xbutton.x / AW.sc;
            double my = AW.oy + ev->xbutton.y / AW.sc;
            AW.sc *= f;
            AW.ox = mx - ev->xbutton.x / AW.sc;
            AW.oy = my - ev->xbutton.y / AW.sc;
            aw_draw();
        } else if (b == 1 || b == 2) {  /* drag: pan */
            AW.drag = 1;
            AW.mx = ev->xbutton.x;
            AW.my = ev->xbutton.y;
            AW.dox = AW.ox;
            AW.doy = AW.oy;
        } else if (b == 3) {            /* fit */
            AW.fitted = 0;
            aw_draw();
        }
    } else if (ev->type == ButtonRelease) {
        AW.drag = 0;
    } else if (ev->type == MotionNotify) {
        double f = unit_factor(units[AW.unit]);
        double x = AW.ox + ev->xmotion.x / AW.sc;
        double y = AW.oy + ev->xmotion.y / AW.sc;
        char buf[96];
        if (AW.drag) {
            AW.ox = AW.dox - (ev->xmotion.x - AW.mx) / AW.sc;
            AW.oy = AW.doy - (ev->xmotion.y - AW.my) / AW.sc;
            aw_draw();
        }
        /* as in the DXF file: origin at the lower left of the board */
        snprintf(buf, sizeof buf, "x %.4g  y %.4g %s", (x - AW.a->x0) * f,
                 (AW.a->y1 - y) * f, units[AW.unit]);
        set_coords(buf);
    }
}

static void aw_forget(void)
{
    AW.win = NULL;
    AW.canvas = AW.info = NULL;
    if (AW.gc) XFreeGC(XtDisplay(toplevel), AW.gc);
    AW.gc = 0;
    artwork_free(AW.a);
    AW.a = NULL;
}

static void aw_close_cb(MdiWin *m, void *d)
{
    (void)d;
    aw_forget();
    mdi_destroy(m);
}

static void dxf_cb(const char *fn, void *d)
{
    char err[256], path[1100];
    size_t L = strlen(fn);
    (void)d;
    if (!AW.a) aw_rebuild();
    if (!AW.a) return;
    if (L < 4 || strcasecmp(fn + L - 4, ".dxf"))
        snprintf(path, sizeof path, "%s.dxf", fn);
    else
        snprintf(path, sizeof path, "%s", fn);
    if (!artwork_write_dxf(AW.a, path, units[AW.unit], 1, err, sizeof err)) {
        dlg_error(err);
        return;
    }
    status("artwork written to %s (%s)%s", path, units[AW.unit],
           AW.a->nwarn ? ", with warnings: see REPORT" : "");
}

void artwork_export_dialog(void)
{
    static char init[1100];
    if (!AW.win) artwork_open();
    if (D->filename[0]) {     /* lpf.dsn -> /dir/lpf.dxf */
        char cwd[1024] = ".";
        size_t L;
        if (D->filename[0] == '/') snprintf(init, sizeof init, "%s", D->filename);
        else {
            if (!getcwd(cwd, sizeof cwd)) strcpy(cwd, ".");
            snprintf(init, sizeof init, "%.500s/%.500s", cwd, D->filename);
        }
        L = strlen(init);
        if (L > 4 && !strcmp(init + L - 4, ".dsn")) init[L - 4] = 0;
        strncat(init, ".dxf", sizeof init - strlen(init) - 1);
        dlg_file_initial(init);
    }
    dlg_file("EXPORT ARTWORK (DXF)", "*.dxf", 1, dxf_cb, NULL);
}

static void aw_button(Widget w, XtPointer cd, XtPointer cb)
{
    const char *a = cd;
    (void)w; (void)cb;
    if (!strcmp(a, "rebuild")) aw_rebuild();
    else if (!strcmp(a, "fit")) { AW.fitted = 0; aw_draw(); }
    else if (!strcmp(a, "dxf")) artwork_export_dialog();
    else if (!strcmp(a, "report") && AW.a)
        textwin_show("artwork", "ARTWORK REPORT", artwork_report(AW.a));
}

static void aw_unit(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cb;
    AW.unit = (int)(long)cd;
}

static Widget aw_pbutton(Widget parent, const char *label, const char *act)
{
    Widget b = XtVaCreateManagedWidget("plotButton", xmPushButtonWidgetClass,
                                       parent, XtVaTypedArg, XmNlabelString,
                                       XmRString, label,
                                       (int)strlen(label) + 1, NULL);
    XtAddCallback(b, XmNactivateCallback, aw_button, (XtPointer)act);
    return b;
}

void artwork_open(void)
{
    Widget rc, pull, opt, it;
    Arg args[2];
    int i;
    char title[200];

    if (AW.win) {
        mdi_raise(AW.win);
        aw_rebuild();
        return;
    }
    snprintf(title, sizeof title, "ARTWORK  %s", D->title[0] ? D->title : "");
    AW.win = mdi_create(title, 60, 40, 760, 520, aw_close_cb, NULL);
    rc = XtVaCreateManagedWidget("plotBar", xmRowColumnWidgetClass,
                                 AW.win->work, XmNorientation, XmHORIZONTAL,
                                 XmNspacing, 2, XmNmarginHeight, 1,
                                 XmNmarginWidth, 1,
                                 XmNtopAttachment, XmATTACH_FORM,
                                 XmNleftAttachment, XmATTACH_FORM,
                                 XmNrightAttachment, XmATTACH_FORM, NULL);
    aw_pbutton(rc, "REBUILD", "rebuild");
    aw_pbutton(rc, "FIT", "fit");
    aw_pbutton(rc, "DXF...", "dxf");
    aw_pbutton(rc, "REPORT", "report");
    pull = XmCreatePulldownMenu(rc, "unitPull", NULL, 0);
    for (i = 0; i < 4; i++) {
        it = XtVaCreateManagedWidget("typeItem", xmPushButtonGadgetClass, pull,
                                     XtVaTypedArg, XmNlabelString, XmRString,
                                     units[i], (int)strlen(units[i]) + 1, NULL);
        XtAddCallback(it, XmNactivateCallback, aw_unit, (XtPointer)(long)i);
        if (i == AW.unit) XtVaSetValues(pull, XmNmenuHistory, it, NULL);
    }
    XtSetArg(args[0], XmNsubMenuId, pull);
    opt = XmCreateOptionMenu(rc, "unitOpt", args, 1);
    XtUnmanageChild(XmOptionLabelGadget(opt));
    XtVaSetValues(opt, XmNmarginHeight, 0, NULL);
    XtManageChild(opt);
    AW.info = XtVaCreateManagedWidget("artInfo", xmLabelWidgetClass, rc,
                                      XtVaTypedArg, XmNlabelString, XmRString,
                                      " ", 2, NULL);
    AW.canvas = XtVaCreateManagedWidget("artCanvas", xmDrawingAreaWidgetClass,
                                        AW.win->work,
                                        XmNtopAttachment, XmATTACH_WIDGET,
                                        XmNtopWidget, rc,
                                        XmNleftAttachment, XmATTACH_FORM,
                                        XmNrightAttachment, XmATTACH_FORM,
                                        XmNbottomAttachment, XmATTACH_FORM,
                                        XmNmarginWidth, 0, XmNmarginHeight, 0,
                                        NULL);
    XtAddCallback(AW.canvas, XmNexposeCallback, aw_expose, NULL);
    XtAddCallback(AW.canvas, XmNresizeCallback, aw_resize, NULL);
    XtAddEventHandler(AW.canvas, ButtonPressMask | ButtonReleaseMask |
                      PointerMotionMask, False, aw_event, NULL);
    mdi_show(AW.win);
    aw_rebuild();
}

/* another design was opened, or the page was changed a lot */
void artwork_refresh(void)
{
    char title[200];
    if (!AW.win) return;
    snprintf(title, sizeof title, "ARTWORK  %s", D->title[0] ? D->title : "");
    mdi_set_title(AW.win, title);
    aw_rebuild();
}

void artwork_close(void)
{
    MdiWin *m = AW.win;
    if (!m) return;
    aw_forget();
    mdi_destroy(m);
}
