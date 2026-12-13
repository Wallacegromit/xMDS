/*
 * xMDS - plot.c : DISPLAY windows (rectangular, Smith chart, polar,
 *                 table), markers, zoom, CSV export.
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <ctype.h>
#include <Xm/Form.h>
#include <Xm/RowColumn.h>
#include <Xm/PushB.h>
#include <Xm/PushBG.h>
#include <Xm/SeparatoG.h>
#include <Xm/DrawingA.h>
#include "xmds.h"

static GC pgc;
static Plot *current;

static const char *trace_colors[MAXTRACE] = {
    "#e00000", "#00a000", "#0000e0", "#c000c0", "#e08000", "#008080",
    "#806000", "#000000"
};

typedef struct {
    int     ok;
    char    label[EXPRLEN + NAMELEN + 4];
    char    err[128];
    const Dataset *ds;
    int     n;
    double *x;          /* scale */
    CVec    y;
    /* Monte Carlo runs of the dataset (none: nmc = 0) */
    int     nmc;
    CVec   *mcy;
    double **mcx;
    const signed char *mcpass;
} TData;

Plot *plot_current(void) { return current; }

/* ------------------------------------------------------------------ */
/* data                                                               */
/* ------------------------------------------------------------------ */
static const Dataset *pick_dataset(Plot *p, const char *expr, const char **rest)
{
    const char *colon = strchr(expr, ':');
    const char *paren = strchr(expr, '(');
    *rest = expr;
    if (colon && (!paren || colon < paren)) {
        char nm[NAMELEN];
        int n = (int)(colon - expr);
        if (n >= NAMELEN) n = NAMELEN - 1;
        memcpy(nm, expr, n);
        nm[n] = 0;
        *rest = colon + 1;
        return dataset_find(nm);
    }
    if (p->dataset[0]) return dataset_find(p->dataset);
    return NULL;   /* auto */
}

static void tdata_eval(Plot *p, const char *expr, TData *t)
{
    const char *e;
    const Dataset *ds = pick_dataset(p, expr, &e), *d;
    int i;
    memset(t, 0, sizeof *t);
    strlcpy0(t->label, expr, sizeof t->label);
    if (!datasets) { snprintf(t->err, sizeof t->err, "no data"); return; }
    if (ds) {
        if (!expr_eval(e, ds, &t->y, t->err, sizeof t->err)) return;
    } else if (p->dataset[0] || e != expr) {
        snprintf(t->err, sizeof t->err, "dataset not found");
        return;
    } else {
        /* automatic: first dataset where the expression evaluates;
           prefer swept data over the operating point */
        int pass;
        /* pass 0: simulated sweeps, 1: imported data files, 2: op */
        for (pass = 0; pass < 3 && !ds; pass++)
            for (d = datasets; d; d = d->next) {
                char err[128];
                int cls = d->imported ? 1 : (d->npts <= 1 ? 2 : 0);
                if (cls != pass) continue;
                if (expr_eval(e, d, &t->y, err, sizeof err)) { ds = d; break; }
                if (!t->err[0]) strlcpy0(t->err, err, sizeof t->err);
            }
        if (!ds) return;
    }
    t->ds = ds;
    t->n = t->y.n;
    t->x = calloc(t->n ? t->n : 1, sizeof(double));
    for (i = 0; i < t->n; i++)
        t->x[i] = (ds->npts > 1 && t->n == ds->npts && !t->y.curve)
                  ? ds->re[0][i] : i;
    t->ok = 1;
    if (ds->nmc > 0) {
        int r;
        t->nmc = ds->nmc;
        t->mcpass = ds->mcpass;
        t->mcy = calloc(ds->nmc, sizeof(CVec));
        t->mcx = calloc(ds->nmc, sizeof(double *));
        for (r = 0; r < ds->nmc; r++) {
            const Dataset *d = ds->mc[r];
            char err[128];
            if (!d || !expr_eval(e, d, &t->mcy[r], err, sizeof err)) {
                memset(&t->mcy[r], 0, sizeof(CVec));
                continue;
            }
            t->mcx[r] = calloc(t->mcy[r].n ? t->mcy[r].n : 1, sizeof(double));
            for (i = 0; i < t->mcy[r].n; i++)
                t->mcx[r][i] = (d->npts > 1 && t->mcy[r].n == d->npts &&
                                !t->mcy[r].curve)
                               ? d->re[0][i] : i;
        }
    }
}

static void tdata_free(TData *t)
{
    int r;
    free(t->x);
    cvec_free(&t->y);
    for (r = 0; r < t->nmc; r++) {
        cvec_free(&t->mcy[r]);
        free(t->mcx[r]);
    }
    free(t->mcy);
    free(t->mcx);
}

static double mcval(const CVec *v, int i)
{
    if (v->iscomplex) return hypot(v->re[i], v->im[i]);
    return v->re[i];
}

/* light tint of a trace colour for the Monte Carlo runs; runs that miss
   a goal are grey */
static unsigned long mc_color(int k, int pass)
{
    unsigned r, g, b;
    char buf[16];
    if (pass == 0) return color("#b4b4b4");
    if (sscanf(trace_colors[k], "#%2x%2x%2x", &r, &g, &b) != 3) return color("#c0c0c0");
    snprintf(buf, sizeof buf, "#%02x%02x%02x", r + (255 - r) * 3 / 5,
             g + (255 - g) * 3 / 5, b + (255 - b) * 3 / 5);
    return color(buf);
}

/* parameter sweep: value i of n coloured from blue (first) to red;
   shade j of m (second variable) from dark (first) to light (last) */
static unsigned long sweep_shade(int r, int n, int j, int sm)
{
    double h = n > 1 ? 240.0 * (1 - (double)r / (n - 1)) : 240.0;
    double s = 0.9, v = 0.85, c = v * s, x, m = v - c, rr, gg, bb;
    char buf[16];
    double hp = h / 60;
    x = c * (1 - fabs(fmod(hp, 2) - 1));
    if (hp < 1) { rr = c; gg = x; bb = 0; }
    else if (hp < 2) { rr = x; gg = c; bb = 0; }
    else if (hp < 3) { rr = 0; gg = c; bb = x; }
    else { rr = 0; gg = x; bb = c; }
    rr += m; gg += m; bb += m;
    if (sm > 1) {
        double f = -0.5 + 0.85 * (double)j / (sm - 1);     /* -0.5..0.35 */
        if (f < 0) { rr *= 1 + f; gg *= 1 + f; bb *= 1 + f; }
        else { rr += (1 - rr) * f; gg += (1 - gg) * f; bb += (1 - bb) * f; }
    }
    snprintf(buf, sizeof buf, "#%02x%02x%02x", (int)lrint(rr * 255),
             (int)lrint(gg * 255), (int)lrint(bb * 255));
    return color(buf);
}

static unsigned long sweep_color(int r, int n)
{
    return sweep_shade(r, n, 0, 1);
}

/* colour of run r of a sweep dataset */
static unsigned long sweep_run_color(const Dataset *ds, int r)
{
    int n1 = ds->sweepn1 > 0 ? ds->sweepn1 : ds->nmc;
    int n2 = ds->sweepn2 > 0 ? ds->sweepn2 : 1;
    return sweep_shade(r % n1, n1, r / n1, n2);
}

/* colour of run r of trace k */
static unsigned long run_color(const TData *t, int k, int r)
{
    if (t->ds && t->ds->sweep) return sweep_run_color(t->ds, r);
    return mc_color(k, t->mcpass ? t->mcpass[r] : 1);
}

/* line of trace k: run r (-1 = the trace itself). A parameter sweep
   gives the colour to the value and a line style to each trace, and
   draws the design's own value thin and black */
static void set_trace_gc(Plot *p, const TData *t, int k, int r)
{
    Display *dpy = XtDisplay(p->canvas);
    static const char dash[4][4] = { {0}, {7, 4}, {2, 3}, {8, 3, 2, 3} };
    static const int ndash[4] = { 0, 2, 2, 4 };
    if (t->ds && t->ds->sweep) {
        int st = k % 4;
        XSetForeground(dpy, pgc, r >= 0 ? sweep_run_color(t->ds, r)
                                        : color("black"));
        XSetLineAttributes(dpy, pgc, r >= 0 ? 2 : 1,
                           st ? LineOnOffDash : LineSolid, CapButt, JoinRound);
        if (st) XSetDashes(dpy, pgc, 0, dash[st], ndash[st]);
        return;
    }
    XSetForeground(dpy, pgc, r >= 0 ? run_color(t, k, r)
                                    : color(trace_colors[k]));
    XSetLineAttributes(dpy, pgc, r >= 0 ? 1 : 2, LineSolid, CapRound,
                       JoinRound);
}

static double yval(const TData *t, int i)
{
    if (t->y.iscomplex) return hypot(t->y.re[i], t->y.im[i]);
    return t->y.re[i];
}

static const char *scale_name(const TData *t)
{
    if (!t->ds || t->ds->npts <= 1 || t->y.curve) return "index";
    return t->ds->vname[0];
}

static const char *scale_unit(const char *nm)
{
    if (!strcasecmp(nm, "frequency")) return "Hz";
    if (!strcasecmp(nm, "time")) return "s";
    if (!strncasecmp(nm, "v(", 2) || !strncasecmp(nm, "v-sweep", 7)) return "V";
    if (!strncasecmp(nm, "i(", 2) || !strncasecmp(nm, "i-sweep", 7)) return "A";
    return "";
}

/* ------------------------------------------------------------------ */
/* axis helpers                                                       */
/* ------------------------------------------------------------------ */
static double nicenum(double x, int rnd)
{
    double e, f, nf;
    if (x <= 0) return 1;
    e = floor(log10(x));
    f = x / pow(10, e);
    if (rnd) nf = f < 1.5 ? 1 : f < 3 ? 2 : f < 7 ? 5 : 10;
    else nf = f <= 1 ? 1 : f <= 2 ? 2 : f <= 5 ? 5 : 10;
    return nf * pow(10, e);
}

static void nice_range(double lo, double hi, int nt, double *nlo, double *nhi,
                       double *step, int expand)
{
    double r;
    if (!isfinite(lo) || !isfinite(hi)) { lo = 0; hi = 1; }
    if (hi - lo <= 1e-9 * (fabs(lo) + fabs(hi)) || hi <= lo) {
        double d = fabs(lo) * 0.1 + 1e-12;
        if (lo == 0) d = 1;
        lo -= d; hi += d;
    }
    r = nicenum(hi - lo, 0);
    *step = nicenum(r / (nt - 1), 1);
    if (expand) {
        *nlo = floor(lo / *step) * *step;
        *nhi = ceil(hi / *step) * *step;
    } else {
        *nlo = lo;
        *nhi = hi;
    }
}

/* format a tick value: the SI prefix comes from 'amax' (largest
   magnitude on the axis), the number of decimals from 'step' */
static void fmt_tick(double v, double step, double amax, char *buf, int n)
{
    static const char *pre[] = { "f", "p", "n", "u", "m", "", "k", "M", "G", "T" };
    double sc, ss;
    int e, dec;
    char *p;
    step = fabs(step);
    amax = fabs(amax);
    if (amax <= 0) amax = fabs(v);
    if (step > 0 && fabs(v) < step * 1e-6) v = 0;
    if (amax == 0) { snprintf(buf, n, "0"); return; }
    e = (int)floor(log10(amax) / 3.0);
    if (e < -5) e = -5;
    if (e > 4) e = 4;
    if (e == -1 && amax >= 0.01) e = 0;
    sc = pow(10, 3 * e);
    ss = step > 0 ? step / sc : fabs(v / sc);
    dec = ss > 0 ? (int)ceil(-log10(ss) - 1e-9) : 0;
    if (dec < 0) dec = 0;
    if (dec > 8) dec = 8;
    snprintf(buf, n, "%.*f", dec, v / sc);
    if (strchr(buf, '.')) {          /* strip trailing zeros */
        p = buf + strlen(buf) - 1;
        while (*p == '0') *p-- = 0;
        if (*p == '.') *p = 0;
    }
    if (!strcmp(buf, "-0")) strcpy(buf, "0");
    if (strcmp(buf, "0")) strncat(buf, pre[e + 5], n - strlen(buf) - 1);
}

/* data -> pixel for rectangular plots */
static int tx(Plot *p, double x)
{
    double f;
    if (p->xlog && p->cx0 > 0)
        f = (log10(x > 0 ? x : 1e-300) - log10(p->cx0)) /
            (log10(p->cx1) - log10(p->cx0));
    else
        f = (x - p->cx0) / (p->cx1 - p->cx0);
    f = p->px0 + f * (p->px1 - p->px0);
    if (f < -30000) f = -30000;
    if (f > 30000) f = 30000;
    return (int)lrint(f);
}

static int ty(Plot *p, double y)
{
    double f = p->py1 - (y - p->cy0) / (p->cy1 - p->cy0) * (p->py1 - p->py0);
    if (!isfinite(f)) f = 30000;
    if (f < -30000) f = -30000;
    if (f > 30000) f = 30000;
    return (int)lrint(f);
}

static double inv_tx(Plot *p, int px)
{
    double f = (double)(px - p->px0) / (p->px1 - p->px0);
    if (p->xlog && p->cx0 > 0)
        return pow(10, log10(p->cx0) + f * (log10(p->cx1) - log10(p->cx0)));
    return p->cx0 + f * (p->cx1 - p->cx0);
}

static double inv_ty(Plot *p, int py)
{
    double f = (double)(p->py1 - py) / (p->py1 - p->py0);
    return p->cy0 + f * (p->cy1 - p->cy0);
}

/* polar/smith mapping (center cx,cy radius in px0..) */
static void gpt(Plot *p, double re, double im, double rmax, int *x, int *y)
{
    double cx = (p->px0 + p->px1) / 2.0, cy = (p->py0 + p->py1) / 2.0;
    double R = (p->px1 - p->px0) / 2.0;
    double fx = cx + re / rmax * R, fy = cy - im / rmax * R;
    if (fx < -30000) fx = -30000;
    if (fx > 30000) fx = 30000;
    if (fy < -30000) fy = -30000;
    if (fy > 30000) fy = 30000;
    *x = (int)lrint(fx);
    *y = (int)lrint(fy);
}

/* ------------------------------------------------------------------ */
/* drawing                                                            */
/* ------------------------------------------------------------------ */
static void dstr(Plot *p, int x, int y, const char *s, int align)
{
    Display *dpy = XtDisplay(p->canvas);
    XFontStruct *fs = font_get(12);
    int w = XTextWidth(fs, s, (int)strlen(s));
    XSetFont(dpy, pgc, fs->fid);
    if (align == 1) x -= w / 2;
    else if (align == 2) x -= w;
    XDrawString(dpy, p->pix, pgc, x, y, s, (int)strlen(s));
}

/* returns the number of lines */
static int draw_legend(Plot *p, TData *t, int nt, int x, int y)
{
    Display *dpy = XtDisplay(p->canvas);
    int i;
    const Dataset *sw = NULL;
    for (i = 0; i < nt; i++) {
        char buf[EXPRLEN + 160];
        XSetForeground(dpy, pgc, color(trace_colors[i]));
        if (t[i].ok)
            snprintf(buf, sizeof buf, "%s%s%s", t[i].label,
                     p->dataset[0] || !t[i].ds ? "" : "  [",
                     p->dataset[0] || !t[i].ds ? "" : t[i].ds->name);
        else
            snprintf(buf, sizeof buf, "%s  (%s)", t[i].label, t[i].err);
        if (t[i].ok && !p->dataset[0] && t[i].ds) strcat(buf, "]");
        if (t[i].ok && t[i].y.curve && t[i].n == 0)
            strcat(buf, t[i].y.chartstab > 0 ? "  (outside the chart: "
                        "all stable)" : t[i].y.chartstab < 0 ?
                        "  (the whole chart is unstable)" :
                        "  (outside the chart)");
        if (t[i].ok && t[i].nmc) {
            char m[48];
            if (t[i].ds->sweep) {
                snprintf(m, sizeof m, t[i].ds->sweepval2 ? "  (+%d runs)" :
                         "  (+%d values)", t[i].nmc);
                if (!sw) sw = t[i].ds;
            } else
                snprintf(m, sizeof m, "  (+%d runs)", t[i].nmc);
            strcat(buf, m);
        }
        if (t[i].ok && t[i].ds && t[i].ds->sweep) {
            /* the line style of the trace; its colour is the value */
            set_trace_gc(p, &t[i], i, -1);
            XSetLineAttributes(dpy, pgc, 2, (i % 4) ? LineOnOffDash :
                               LineSolid, CapButt, JoinRound);
            XDrawLine(dpy, p->pix, pgc, x - 4, y + i * 14 - 3, x + 14,
                      y + i * 14 - 3);
            XSetLineAttributes(dpy, pgc, 1, LineSolid, CapRound, JoinRound);
        } else
            XFillRectangle(dpy, p->pix, pgc, x, y + i * 14 - 4, 14, 3);
        dstr(p, x + 18, y + i * 14, buf, 0);
    }
    if (sw) {
        /* the swept values, each in the colour (first variable) or the
           shade (second variable) of its runs */
        XFontStruct *fs = font_get(12);
        int n1 = sw->sweepn1 > 0 ? sw->sweepn1 : sw->nmc;
        int n2 = sw->sweepn2 > 0 && sw->sweepval2 ? sw->sweepn2 : 1;
        int line, maxx = p->pw - 10;
        for (line = 0; line < (sw->sweepval2 ? 2 : 1); line++) {
            int px = x + 18, py = y + (nt + line) * 14, r;
            int n = line ? n2 : n1;
            char s[64];
            snprintf(s, sizeof s, "%s =", line ? sw->sweepvar2 : sw->sweepvar);
            XSetForeground(dpy, pgc, color("black"));
            dstr(p, px, py, s, 0);
            px += XTextWidth(fs, s, (int)strlen(s)) + 6;
            for (r = 0; r < n; r++) {
                int w;
#define SWV(r) (line ? sw->sweepval2[(r) * n1] : sw->sweepval[r])
                fmt_eng(SWV(r), "", s, sizeof s);
                w = XTextWidth(fs, s, (int)strlen(s));
                if (px + w > maxx - 60 && r < n - 1) {
                    /* no room: the last value after "..." */
                    XSetForeground(dpy, pgc, color("black"));
                    dstr(p, px, py, "...", 0);
                    px += XTextWidth(fs, "...", 3) + 6;
                    r = n - 1;
                    fmt_eng(SWV(r), "", s, sizeof s);
                    w = XTextWidth(fs, s, (int)strlen(s));
                }
#undef SWV
                /* second variable: greys from dark to light */
                if (line) {
                    char g[16];
                    int lv = n > 1 ? 40 + 150 * r / (n - 1) : 40;
                    snprintf(g, sizeof g, "#%02x%02x%02x", lv, lv, lv);
                    XSetForeground(dpy, pgc, color(g));
                } else
                    XSetForeground(dpy, pgc, sweep_color(r, n));
                dstr(p, px, py, s, 0);
                px += w + 8;
            }
            if (line)
                dstr(p, px + 4, py, "(dark to light)", 0);
        }
        return nt + (sw->sweepval2 ? 2 : 1);
    }
    return nt;
}

/* pixel position of the data point of a marker, 0 when it has none */
static int marker_xy(Plot *p, TData *t, int k, int idx, int *x, int *y)
{
    TData *d;
    if (k < 0 || k >= p->ntrace) return 0;
    d = &t[k];
    if (!d->ok || idx < 0 || idx >= d->n) return 0;
    if (p->type == PT_RECT) {
        *x = tx(p, d->x[idx]);
        *y = ty(p, yval(d, idx));
    } else
        gpt(p, d->y.re[idx], d->y.im[idx],
            p->type == PT_SMITH ? 1.0 : p->cy1, x, y);
    return 1;
}

static void draw_markers_readout(Plot *p, TData *t, int smith)
{
    Display *dpy = XtDisplay(p->canvas);
    int i, line = 0;
    for (i = 0; i < p->nmark; i++) {
        Marker *m = &p->mark[i];
        TData *d;
        char buf[256], xs[48], ys[96];
        int px, py;
        if (m->trace < 0 || m->trace >= p->ntrace) continue;
        d = &t[m->trace];
        if (!d->ok || m->idx < 0 || m->idx >= d->n) continue;
        if (!marker_xy(p, t, m->trace, m->idx, &px, &py)) continue;
        XSetForeground(dpy, pgc, color("black"));
        if (i == p->msel)                    /* the selected marker */
            XDrawArc(dpy, p->pix, pgc, px - 11, py - 16, 22, 22, 0,
                     360 * 64);
        {
            XPoint tri[4];
            tri[0].x = px; tri[0].y = py;
            tri[1].x = px - 5; tri[1].y = py - 9;
            tri[2].x = px + 5; tri[2].y = py - 9;
            tri[3] = tri[0];
            XFillPolygon(dpy, p->pix, pgc, tri, 3, Convex, CoordModeOrigin);
        }
        snprintf(buf, sizeof buf, "M%d", i + 1);
        dstr(p, px, py - 12, buf, 1);
        fmt_eng(d->x[m->idx], scale_unit(scale_name(d)), xs, sizeof xs);
        if (smith) {
            double gr = d->y.re[m->idx], gi = d->y.im[m->idx];
            double dr = 1 - gr, di = -gi, dd = dr * dr + di * di;
            double zr = dd ? 50 * ((1 + gr) * dr + gi * di) / dd : 1e99;
            double zi = dd ? 50 * (gi * dr - (1 + gr) * di) / dd : 0;
            double mg = hypot(gr, gi);
            double swr = mg < 1 ? (1 + mg) / (1 - mg) : 999;
            snprintf(ys, sizeof ys, "%.3f/%.1fdeg SWR %.2f Z=%.2f%+.2fj",
                     mg, atan2(gi, gr) * 180 / M_PI, swr, zr, zi);
        } else if (p->type == PT_POLAR) {
            snprintf(ys, sizeof ys, "%.4g / %.2f deg",
                     hypot(d->y.re[m->idx], d->y.im[m->idx]),
                     atan2(d->y.im[m->idx], d->y.re[m->idx]) * 180 / M_PI);
        } else
            snprintf(ys, sizeof ys, "%.5g", yval(d, m->idx));
        snprintf(buf, sizeof buf, "M%d %s: %s", i + 1, xs, ys);
        {
            XFontStruct *fs = font_get(12);
            int w = XTextWidth(fs, buf, (int)strlen(buf));
            int bx = p->px1 - w - 8, by = p->py1 - 8 - (p->nmark - line) * 15;
            XSetForeground(dpy, pgc, color("#ffffe0"));
            XFillRectangle(dpy, p->pix, pgc, bx - 3, by - 11, w + 6, 15);
            XSetForeground(dpy, pgc, color(trace_colors[m->trace]));
            XDrawRectangle(dpy, p->pix, pgc, bx - 3, by - 11, w + 6, 15);
            XSetForeground(dpy, pgc, color("black"));
            dstr(p, bx, by, buf, 0);
        }
        line++;
    }
}

/* ------------------------------------------------------------------ */
/* optimization goals drawn as barriers                               */
/* ------------------------------------------------------------------ */
typedef struct {
    OptGoal g;
    int     trace;              /* index of the trace it applies to */
    double  xa, xb;             /* x extent */
} Barrier;

/* expression without blanks, lower case, without a "DS:" prefix */
static void norm_expr(const char *e, char *out, int n)
{
    const char *colon = strchr(e, ':'), *paren = strchr(e, '(');
    int k = 0;
    if (colon && (!paren || colon < paren)) e = colon + 1;
    for (; *e && k < n - 1; e++)
        if (!isspace((unsigned char)*e)) out[k++] = (char)tolower((unsigned char)*e);
    out[k] = 0;
}

/* the dataset a goal is evaluated on (as in optim.c) */
static const Dataset *goal_ds(const OptGoal *g)
{
    const Dataset *d;
    if (g->ds[0]) return dataset_find(g->ds);
    for (d = datasets; d; d = d->next)
        if (!d->imported) return d;
    return NULL;
}

/* the goals of the page that apply to the traces of this display: same
   expression, same dataset */
static int find_barriers(TData *t, int nt, Barrier *b, int max)
{
    OptGoal g[MAXGOAL];
    int ng = optim_page_goals(g, MAXGOAL), nb = 0, i, k, j;
    for (i = 0; i < ng && nb < max; i++) {
        char ge[VALLEN], te[EXPRLEN + NAMELEN + 4];
        const Dataset *gd = goal_ds(&g[i]);
        if (!gd) continue;
        norm_expr(g[i].expr, ge, sizeof ge);
        for (k = 0; k < nt; k++) {
            double lo = 1e300, hi = -1e300;
            if (!t[k].ok || t[k].ds != gd || t[k].n < 2) continue;
            norm_expr(t[k].label, te, sizeof te);
            if (strcmp(ge, te)) continue;
            for (j = 0; j < t[k].n; j++) {
                if (t[k].x[j] < lo) lo = t[k].x[j];
                if (t[k].x[j] > hi) hi = t[k].x[j];
            }
            b[nb].g = g[i];
            b[nb].trace = k;
            b[nb].xa = g[i].has0 ? g[i].x0 : lo;
            b[nb].xb = g[i].has1 ? g[i].x1 : hi;
            if (b[nb].xa < lo) b[nb].xa = lo;
            if (b[nb].xb > hi) b[nb].xb = hi;
            if (b[nb].xb > b[nb].xa) nb++;
            break;
        }
    }
    return nb;
}

/* a thick line at the goal value with hatching on the forbidden side
   (above for "<", below for ">"); "=" is a dashed line */
static void draw_barrier(Plot *p, const Barrier *b)
{
    Display *dpy = XtDisplay(p->canvas);
    int xa = tx(p, b->xa), xb = tx(p, b->xb), y = ty(p, b->g.val), x;
    int side = b->g.op == '<' ? -1 : 1;          /* pixel direction */
    char buf[96];
    if (xa < p->px0) xa = p->px0;
    if (xb > p->px1) xb = p->px1;
    if (xb <= xa || y < p->py0 - 2 || y > p->py1 + 2) return;
    XSetForeground(dpy, pgc, color(trace_colors[b->trace]));
    if (b->g.op == '=') {
        XSetLineAttributes(dpy, pgc, 2, LineOnOffDash, CapButt, JoinMiter);
        XDrawLine(dpy, p->pix, pgc, xa, y, xb, y);
    } else {
        XSetLineAttributes(dpy, pgc, 3, LineSolid, CapButt, JoinMiter);
        XDrawLine(dpy, p->pix, pgc, xa, y, xb, y);
        XSetLineAttributes(dpy, pgc, 1, LineSolid, CapButt, JoinMiter);
        for (x = xa; x + 6 <= xb; x += 8)
            XDrawLine(dpy, p->pix, pgc, x, y, x + 6, y + side * 7);
        /* ends of a limited range */
        if (b->g.has0) XDrawLine(dpy, p->pix, pgc, xa, y, xa, y + side * 9);
        if (b->g.has1) XDrawLine(dpy, p->pix, pgc, xb, y, xb, y + side * 9);
    }
    XSetLineAttributes(dpy, pgc, 1, LineSolid, CapRound, JoinRound);
    snprintf(buf, sizeof buf, "%s %c %g", b->g.name, b->g.op, b->g.val);
    {
        XFontStruct *fs = font_get(12);
        int w = XTextWidth(fs, buf, (int)strlen(buf)), lx = xa + 3;
        int ly = b->g.op == '<' ? y - 10 : y + 19;
        if (lx + w > p->px1 - 2) lx = p->px1 - 2 - w;
        if (lx < p->px0 + 2) lx = p->px0 + 2;
        Pixel bg;
        XtVaGetValues(p->canvas, XmNbackground, &bg, NULL);
        XSetForeground(dpy, pgc, bg);
        XFillRectangle(dpy, p->pix, pgc, lx - 1, ly - fs->ascent,
                       w + 2, fs->ascent + fs->descent);
        XSetForeground(dpy, pgc, color(trace_colors[b->trace]));
        dstr(p, lx, ly, buf, 0);
    }
}

static void draw_rect(Plot *p, TData *t, int nt)
{
    Display *dpy = XtDisplay(p->canvas);
    double xlo = 1e300, xhi = -1e300, ylo = 1e300, yhi = -1e300, xs, ys, v;
    int i, k, any = 0;
    char buf[64];
    unsigned long gridc = color("#c070a0");
    Barrier bar[MAXGOAL];
    int nbar = find_barriers(t, nt, bar, MAXGOAL), r;

    for (k = 0; k < nt; k++) {
        if (!t[k].ok) continue;
        for (i = 0; i < t[k].n; i++) {
            double y = yval(&t[k], i);
            if (!isfinite(y)) continue;
            if (t[k].x[i] < xlo) xlo = t[k].x[i];
            if (t[k].x[i] > xhi) xhi = t[k].x[i];
            if (y < ylo) ylo = y;
            if (y > yhi) yhi = y;
            any = 1;
        }
        for (r = 0; r < t[k].nmc; r++)
            for (i = 0; i < t[k].mcy[r].n; i++) {
                double y = mcval(&t[k].mcy[r], i);
                if (!isfinite(y)) continue;
                if (y < ylo) ylo = y;
                if (y > yhi) yhi = y;
            }
    }
    if (!any) { xlo = 0; xhi = 1; ylo = 0; yhi = 1; }
    for (k = 0; k < nbar; k++) {             /* keep the goals in view */
        if (bar[k].g.val < ylo) ylo = bar[k].g.val;
        if (bar[k].g.val > yhi) yhi = bar[k].g.val;
    }
    if (p->autoscale) {
        double s;
        nice_range(xlo, xhi, 9, &p->cx0, &p->cx1, &s, 0);
        nice_range(ylo, yhi, 9, &p->cy0, &p->cy1, &s, 1);
        if (p->xlog && xlo > 0 && xhi > xlo) { p->cx0 = xlo; p->cx1 = xhi; }
    } else {
        p->cx0 = p->xmin; p->cx1 = p->xmax;
        p->cy0 = p->ymin; p->cy1 = p->ymax;
        if (p->cx1 <= p->cx0) p->cx1 = p->cx0 + 1;
        if (p->cy1 <= p->cy0) p->cy1 = p->cy0 + 1;
    }
    if (p->xlog && p->cx0 <= 0) {
        p->cx0 = xlo > 0 ? xlo : 1;
        if (p->cx1 <= p->cx0) p->cx1 = p->cx0 * 10;
    }
    /* grid */
    XSetLineAttributes(dpy, pgc, 1, LineSolid, CapButt, JoinMiter);
    if (p->xlog && p->cx0 > 0) {
        double d;
        for (d = pow(10, floor(log10(p->cx0))); d <= p->cx1 * 1.0001; d *= 10) {
            int m;
            for (m = 1; m < 10; m++) {
                double x = d * m;
                if (x < p->cx0 * 0.9999 || x > p->cx1 * 1.0001) continue;
                XSetForeground(dpy, pgc, m == 1 ? gridc : color("#ecd0e0"));
                XDrawLine(dpy, p->pix, pgc, tx(p, x), p->py0, tx(p, x), p->py1);
                if (m == 1) {
                    XSetForeground(dpy, pgc, color("black"));
                    fmt_tick(x, x, x, buf, sizeof buf);
                    dstr(p, tx(p, x), p->py1 + 14, buf, 1);
                }
            }
        }
    } else {
        double x0, x1;
        nice_range(p->cx0, p->cx1, 9, &x0, &x1, &xs, 1);
        for (v = x0; v <= p->cx1 + xs * 1e-6; v += xs) {
            if (v < p->cx0 - xs * 1e-6) continue;
            XSetForeground(dpy, pgc, gridc);
            XDrawLine(dpy, p->pix, pgc, tx(p, v), p->py0, tx(p, v), p->py1);
            XSetForeground(dpy, pgc, color("black"));
            fmt_tick(v, xs, fmax(fabs(p->cx0), fabs(p->cx1)), buf, sizeof buf);
            dstr(p, tx(p, v), p->py1 + 14, buf, 1);
        }
    }
    {
        double y0, y1;
        nice_range(p->cy0, p->cy1, 9, &y0, &y1, &ys, 1);
        for (v = y0; v <= p->cy1 + ys * 1e-6; v += ys) {
            if (v < p->cy0 - ys * 1e-6) continue;
            XSetForeground(dpy, pgc, gridc);
            XDrawLine(dpy, p->pix, pgc, p->px0, ty(p, v), p->px1, ty(p, v));
            XSetForeground(dpy, pgc, color("black"));
            fmt_tick(v, ys, fmax(fabs(p->cy0), fabs(p->cy1)), buf, sizeof buf);
            dstr(p, p->px0 - 4, ty(p, v) + 4, buf, 2);
        }
    }
    XSetForeground(dpy, pgc, color("black"));
    XDrawRectangle(dpy, p->pix, pgc, p->px0, p->py0, p->px1 - p->px0,
                   p->py1 - p->py0);
    /* x title */
    for (k = 0; k < nt; k++)
        if (t[k].ok) {
            const char *sn = scale_name(&t[k]);
            snprintf(buf, sizeof buf, "%s%s%s%s", sn, *scale_unit(sn) ? " (" : "",
                     scale_unit(sn), *scale_unit(sn) ? ")" : "");
            dstr(p, (p->px0 + p->px1) / 2, p->py1 + 30, buf, 1);
            break;
        }
    /* traces */
    XSetClipRectangles(dpy, pgc, 0, 0,
                       &(XRectangle){ (short)p->px0, (short)p->py0,
                                      (unsigned short)(p->px1 - p->px0 + 1),
                                      (unsigned short)(p->py1 - p->py0 + 1) },
                       1, Unsorted);
    /* Monte Carlo runs behind everything: failing ones first */
    XSetLineAttributes(dpy, pgc, 1, LineSolid, CapRound, JoinRound);
    {
        int pass;
        for (pass = 0; pass <= 1; pass++)
            for (k = 0; k < nt; k++)
                for (r = 0; t[k].ok && r < t[k].nmc; r++) {
                    const CVec *v = &t[k].mcy[r];
                    XPoint *pts;
                    int np = 0, pr = t[k].mcpass ? t[k].mcpass[r] : 1;
                    if (v->n < 2 || (pr == 0) != (pass == 0)) continue;
                    set_trace_gc(p, &t[k], k, r);
                    pts = malloc(v->n * sizeof(XPoint));
                    for (i = 0; i < v->n; i++) {
                        double y = mcval(v, i);
                        if (!isfinite(y)) {
                            if (np > 1) XDrawLines(dpy, p->pix, pgc, pts, np,
                                                   CoordModeOrigin);
                            np = 0;
                            continue;
                        }
                        pts[np].x = (short)tx(p, t[k].mcx[r][i]);
                        pts[np].y = (short)ty(p, y);
                        np++;
                    }
                    if (np > 1) XDrawLines(dpy, p->pix, pgc, pts, np, CoordModeOrigin);
                    free(pts);
                }
    }
    for (k = 0; k < nbar; k++) draw_barrier(p, &bar[k]);
    XSetLineAttributes(dpy, pgc, 2, LineSolid, CapRound, JoinRound);
    for (k = 0; k < nt; k++) {
        XPoint *pts;
        int np = 0;
        if (!t[k].ok || !t[k].n) continue;
        set_trace_gc(p, &t[k], k, -1);
        pts = malloc(t[k].n * sizeof(XPoint));
        for (i = 0; i < t[k].n; i++) {
            double y = yval(&t[k], i);
            if (!isfinite(y)) {
                if (np > 1) XDrawLines(dpy, p->pix, pgc, pts, np, CoordModeOrigin);
                np = 0;
                continue;
            }
            pts[np].x = (short)tx(p, t[k].x[i]);
            pts[np].y = (short)ty(p, y);
            np++;
        }
        if (np > 1) XDrawLines(dpy, p->pix, pgc, pts, np, CoordModeOrigin);
        else if (np == 1)
            XFillArc(dpy, p->pix, pgc, pts[0].x - 3, pts[0].y - 3, 6, 6, 0, 360 * 64);
        free(pts);
    }
    XSetLineAttributes(dpy, pgc, 1, LineSolid, CapRound, JoinRound);
    draw_markers_readout(p, t, 0);
    XSetClipMask(dpy, pgc, None);
    /* rubber band */
    if (p->rb_active) {
        XSetForeground(dpy, pgc, color("#0060ff"));
        XSetLineAttributes(dpy, pgc, 1, LineOnOffDash, CapButt, JoinMiter);
        XDrawRectangle(dpy, p->pix, pgc,
                       p->rbx0 < p->rbx1 ? p->rbx0 : p->rbx1,
                       p->rby0 < p->rby1 ? p->rby0 : p->rby1,
                       abs(p->rbx1 - p->rbx0), abs(p->rby1 - p->rby0));
        XSetLineAttributes(dpy, pgc, 1, LineSolid, CapRound, JoinRound);
    }
}

static void smith_curve(Plot *p, double r, double x, int vary_r)
{
    /* draw constant-x (vary_r) or constant-r curve on the smith chart */
    Display *dpy = XtDisplay(p->canvas);
    XPoint pts[402];
    int i, n = 0;
    for (i = 0; i <= 400; i++) {
        double t = i / 400.0, zr, zi, dr, di, d, gr, gi;
        int px, py;
        if (vary_r) { zr = tan(t * M_PI / 2 * 0.9995); zi = x; }
        else { zi = tan((t - 0.5) * M_PI * 0.9995); zr = r; }
        dr = zr + 1; di = zi; d = dr * dr + di * di;
        gr = ((zr - 1) * dr + zi * di) / d;
        gi = (zi * dr - (zr - 1) * di) / d;
        gpt(p, gr, gi, 1.0, &px, &py);
        pts[n].x = (short)px;
        pts[n].y = (short)py;
        n++;
    }
    XDrawLines(dpy, p->pix, pgc, pts, n, CoordModeOrigin);
}

/* the points of v as lines on a Smith / polar chart, broken where a
   value is not finite (noise data outside its range); pts has room for
   v->n points. Returns the index of the first finite point, -1 if none */
static int polar_lines(Plot *p, const CVec *v, double rmax, XPoint *pts)
{
    Display *dpy = XtDisplay(p->canvas);
    int i, n = 0, first = -1;
    for (i = 0; i <= v->n; i++) {
        int ok = i < v->n && isfinite(v->re[i]) && isfinite(v->im[i]) &&
                 hypot(v->re[i], v->im[i]) < 50 * rmax, x = 0, y = 0;
        if (ok) {                   /* within the 16-bit X coordinates */
            gpt(p, v->re[i], v->im[i], rmax, &x, &y);
            ok = abs(x) < 30000 && abs(y) < 30000;
        }
        if (ok) {
            pts[n].x = (short)x;
            pts[n].y = (short)y;
            n++;
            if (first < 0) first = i;
        } else {
            if (n > 1) XDrawLines(dpy, p->pix, pgc, pts, n, CoordModeOrigin);
            n = 0;
        }
    }
    return first;
}

/* ticks on the unstable side of a stability circle, every 9 pixels */
static void hatch_curve(Plot *p, const CVec *v, double rmax, int smith)
{
    Display *dpy = XtDisplay(p->canvas);
    double ppu = (p->px1 - p->px0) / 2.0 / rmax;    /* pixels per unit */
    double len = 7 / ppu, step = 9 / ppu;
    double acc = step / 2;              /* distance since the last tick */
    int i;
    XSetLineAttributes(dpy, pgc, 1, LineSolid, CapButt, JoinRound);
    for (i = 0; i + 1 < v->n; i++) {
        double dx = v->re[i + 1] - v->re[i], dy = v->im[i + 1] - v->im[i];
        double d = hypot(dx, dy), u;
        if (d <= 0) continue;
        for (u = step - acc; u <= d; u += step) {
            double x = v->re[i] + dx * u / d, y = v->im[i] + dy * u / d;
            /* left normal (-dy, dx), turned by the side of the hatch */
            double nx = -dy / d * v->hatch, ny = dx / d * v->hatch;
            double l = len, ex, ey;
            int x0, y0, x1, y1;
            if (smith && hypot(x + nx * l, y + ny * l) > 1) {
                /* shortened at the chart edge: |p + l n| = 1 */
                double pn = x * nx + y * ny, q = pn * pn - (x * x + y * y - 1);
                l = q > 0 ? -pn + sqrt(q) : 0;
                if (l * ppu < 2) continue;
            }
            ex = x + nx * l;
            ey = y + ny * l;
            gpt(p, x, y, rmax, &x0, &y0);
            gpt(p, ex, ey, rmax, &x1, &y1);
            XDrawLine(dpy, p->pix, pgc, x0, y0, x1, y1);
        }
        acc = d - (u - step);
    }
    XSetLineAttributes(dpy, pgc, 2, LineSolid, CapRound, JoinRound);
}

static void draw_circular(Plot *p, TData *t, int nt, int smith)
{
    Display *dpy = XtDisplay(p->canvas);
    int w = p->px1 - p->px0, h = p->py1 - p->py0, s = w < h ? w : h, i, k;
    int cx = (p->px0 + p->px1) / 2, cy = (p->py0 + p->py1) / 2;
    double rmax = 1.0;
    char buf[64];
    unsigned long gridc = color("#c070a0");

    p->px0 = cx - s / 2; p->px1 = cx + s / 2;
    p->py0 = cy - s / 2; p->py1 = cy + s / 2;

    if (!smith) {
        double mx = 0, st, lo;
        for (k = 0; k < nt; k++)
            if (t[k].ok)
                for (i = 0; i < t[k].n; i++) {
                    double m = hypot(t[k].y.re[i], t[k].y.im[i]);
                    if (isfinite(m) && m > mx) mx = m;
                }
        for (k = 0; k < nt; k++) {
            int r;
            for (r = 0; t[k].ok && r < t[k].nmc; r++)
                for (i = 0; i < t[k].mcy[r].n; i++) {
                    double m = hypot(t[k].mcy[r].re[i], t[k].mcy[r].im[i]);
                    if (isfinite(m) && m > mx) mx = m;
                }
        }
        if (mx <= 0) mx = 1;
        if (p->autoscale) nice_range(0, mx, 5, &lo, &rmax, &st, 1);
        else rmax = p->ymax > 0 ? p->ymax : 1;
        p->cy1 = rmax;
        XSetForeground(dpy, pgc, gridc);
        for (k = 1; k <= 5; k++) {
            int r = (int)lrint(s / 2.0 * k / 5);
            XDrawArc(dpy, p->pix, pgc, cx - r, cy - r, 2 * r, 2 * r, 0, 360 * 64);
        }
        for (k = 0; k < 12; k++) {
            double a = k * M_PI / 6;
            XDrawLine(dpy, p->pix, pgc, cx, cy, cx + (int)(s / 2.0 * cos(a)),
                      cy - (int)(s / 2.0 * sin(a)));
        }
        XSetForeground(dpy, pgc, color("black"));
        for (k = 1; k <= 5; k++) {
            fmt_tick(rmax * k / 5, rmax / 5, rmax, buf, sizeof buf);
            dstr(p, cx + (int)lrint(s / 2.0 * k / 5) - 2, cy + 12, buf, 2);
        }
        for (k = 0; k < 12; k += 3) {
            double a = k * M_PI / 6;
            snprintf(buf, sizeof buf, "%d", k * 30 > 180 ? k * 30 - 360 : k * 30);
            dstr(p, cx + (int)((s / 2.0 + 14) * cos(a)),
                 cy - (int)((s / 2.0 + 10) * sin(a)) + 4, buf, 1);
        }
    } else {
        static const double rv[] = { 0.2, 0.5, 1, 2, 5 };
        XSetForeground(dpy, pgc, gridc);
        XSetLineAttributes(dpy, pgc, 1, LineSolid, CapRound, JoinRound);
        XSetClipRectangles(dpy, pgc, 0, 0,
                           &(XRectangle){ (short)(p->px0 - 1), (short)(p->py0 - 1),
                                          (unsigned short)(s + 3),
                                          (unsigned short)(s + 3) }, 1, Unsorted);
        for (k = 0; k < 5; k++) {
            smith_curve(p, rv[k], 0, 0);
            smith_curve(p, 0, rv[k], 1);
            smith_curve(p, 0, -rv[k], 1);
        }
        XSetClipMask(dpy, pgc, None);
        XSetForeground(dpy, pgc, color("black"));
        XDrawArc(dpy, p->pix, pgc, p->px0, p->py0, s, s, 0, 360 * 64);
        XDrawLine(dpy, p->pix, pgc, p->px0, cy, p->px1, cy);
        for (k = 0; k < 5; k++) {
            int x, y;
            double g = (rv[k] - 1) / (rv[k] + 1);
            gpt(p, g, 0, 1, &x, &y);
            snprintf(buf, sizeof buf, "%g", rv[k]);
            dstr(p, x + 2, y + 12, buf, 0);
        }
        /* the constant SWR circle, MARKER > SWR circle... */
        if (p->swr >= 1) {
            int r = (int)lrint((p->swr - 1) / (p->swr + 1) * s / 2.0);
            unsigned long swrc = color("#8000c0");
            XSetForeground(dpy, pgc, swrc);
            XSetLineAttributes(dpy, pgc, 1, LineOnOffDash, CapRound, JoinRound);
            XDrawArc(dpy, p->pix, pgc, cx - r, cy - r, 2 * r, 2 * r, 0, 360 * 64);
            XSetLineAttributes(dpy, pgc, 1, LineSolid, CapRound, JoinRound);
            /* its label, on the background, above the circle */
            {
                XFontStruct *fs = font_get(12);
                int w, lx, ly;
                Pixel bg;
                snprintf(buf, sizeof buf, "SWR %g", p->swr);
                w = XTextWidth(fs, buf, (int)strlen(buf));
                lx = cx - w / 2;
                ly = cy - r - 5;
                if (ly - fs->ascent < p->py0) ly = cy - r + 12 + fs->ascent;
                XtVaGetValues(p->canvas, XmNbackground, &bg, NULL);
                XSetForeground(dpy, pgc, bg);
                XFillRectangle(dpy, p->pix, pgc, lx - 2, ly - fs->ascent,
                               w + 4, fs->ascent + fs->descent);
                XSetForeground(dpy, pgc, swrc);
                dstr(p, lx, ly, buf, 0);
                XSetForeground(dpy, pgc, color("black"));
            }
        }
    }
    /* Monte Carlo runs */
    XSetLineAttributes(dpy, pgc, 1, LineSolid, CapRound, JoinRound);
    for (k = 0; k < nt; k++) {
        int r;
        for (r = 0; t[k].ok && r < t[k].nmc; r++) {
            const CVec *v = &t[k].mcy[r];
            XPoint *pts;
            if (v->n < 2) continue;
            set_trace_gc(p, &t[k], k, r);
            pts = malloc(v->n * sizeof(XPoint));
            polar_lines(p, v, rmax, pts);
            free(pts);
        }
    }
    /* traces */
    XSetLineAttributes(dpy, pgc, 2, LineSolid, CapRound, JoinRound);
    for (k = 0; k < nt; k++) {
        XPoint *pts;
        if (!t[k].ok || !t[k].n) continue;
        set_trace_gc(p, &t[k], k, -1);
        pts = malloc(t[k].n * sizeof(XPoint));
        i = polar_lines(p, &t[k].y, rmax, pts);
        if (i >= 0 && t[k].n == 1)
            XFillArc(dpy, p->pix, pgc, pts[0].x - 3, pts[0].y - 3, 6, 6, 0, 360 * 64);
        if (t[k].n > 1 && t[k].y.hatch) hatch_curve(p, &t[k].y, rmax, smith);
        /* start dot, on the first drawn point */
        if (i >= 0) {
            int x, y;
            gpt(p, t[k].y.re[i], t[k].y.im[i], rmax, &x, &y);
            XFillRectangle(dpy, p->pix, pgc, x - 2, y - 2, 5, 5);
        }
        free(pts);
    }
    XSetLineAttributes(dpy, pgc, 1, LineSolid, CapRound, JoinRound);
    draw_markers_readout(p, t, smith);
}

static void draw_table(Plot *p, TData *t, int nt)
{
    Display *dpy = XtDisplay(p->canvas);
    XFontStruct *fs = font_get(12);
    int lh = fs->ascent + fs->descent + 1, y = p->py0 + 12, k, i, rows;
    int colw = 150;
    char buf[160];
    TData *all = NULL;
    int nall = 0;

    /* no traces: list every vector of the dataset */
    if (!nt) {
        const Dataset *ds = p->dataset[0] ? dataset_find(p->dataset) : datasets;
        if (ds) {
            int nv = ds->nvars - (ds->npts > 1 ? 1 : 0);
            all = calloc(nv > 0 ? nv : 1, sizeof(TData));
            for (k = 0; k < nv && nall < 64; k++) {
                const char *vn = ds->vname[k + (ds->npts > 1 ? 1 : 0)];
                char e[EXPRLEN];
                snprintf(e, sizeof e, "%s:%s", ds->name, vn);
                tdata_eval(p, e, &all[nall]);
                strlcpy0(all[nall].label, vn, sizeof all[nall].label);
                nall++;
            }
            t = all;
            nt = nall;
        }
    }
    XSetFont(dpy, pgc, fs->fid);
    XSetForeground(dpy, pgc, color("black"));
    if (!nt) { dstr(p, p->px0, y, "no data", 0); return; }

    /* operating point style: name = value list */
    if (t[0].ok && t[0].n == 1) {
        for (k = 0; k < nt; k++) {
            if (k < p->tablescroll) continue;
            XSetForeground(dpy, pgc, color("black"));
            dstr(p, p->px0, y, t[k].label, 0);
            if (t[k].ok) {
                if (t[k].y.iscomplex)
                    snprintf(buf, sizeof buf, "%.6g %+.6gj", t[k].y.re[0], t[k].y.im[0]);
                else
                    fmt_eng(t[k].y.re[0], strncasecmp(t[k].label, "i(", 2) ? "V" : "A",
                            buf, sizeof buf);
            } else
                snprintf(buf, sizeof buf, "%s", t[k].err);
            XSetForeground(dpy, pgc, color("#0000a0"));
            dstr(p, p->px0 + 220, y, buf, 0);
            y += lh;
            if (y > p->py1) break;
        }
    } else {
        int x = p->px0;
        const TData *ref = NULL;
        for (k = 0; k < nt; k++) if (t[k].ok) { ref = &t[k]; break; }
        if (!ref) {
            for (k = 0; k < nt; k++) {
                snprintf(buf, sizeof buf, "%s: %s", t[k].label, t[k].err);
                dstr(p, p->px0, y + k * lh, buf, 0);
            }
            goto out;
        }
        XSetForeground(dpy, pgc, color("black"));
        dstr(p, x, y, scale_name(ref), 0);
        for (k = 0; k < nt; k++) {
            XSetForeground(dpy, pgc, color(trace_colors[k % MAXTRACE]));
            dstr(p, x + colw + k * (colw + 40), y, t[k].label, 0);
        }
        y += lh + 4;
        XSetForeground(dpy, pgc, color("#c070a0"));
        XDrawLine(dpy, p->pix, pgc, p->px0, y - lh + 2, p->px1, y - lh + 2);
        rows = ref->n;
        if (p->tablescroll > rows - 1) p->tablescroll = rows > 0 ? rows - 1 : 0;
        for (i = p->tablescroll; i < rows && y <= p->py1; i++) {
            XSetForeground(dpy, pgc, color("black"));
            fmt_eng(ref->x[i], scale_unit(scale_name(ref)), buf, sizeof buf);
            dstr(p, x, y, buf, 0);
            for (k = 0; k < nt; k++) {
                if (!t[k].ok || i >= t[k].n) continue;
                if (t[k].y.iscomplex)
                    snprintf(buf, sizeof buf, "%.5g %+.5gj", t[k].y.re[i], t[k].y.im[i]);
                else
                    snprintf(buf, sizeof buf, "%.6g", t[k].y.re[i]);
                XSetForeground(dpy, pgc, color("#202060"));
                dstr(p, x + colw + k * (colw + 40), y, buf, 0);
            }
            y += lh;
        }
    }
out:
    for (k = 0; k < nall; k++) tdata_free(&all[k]);
    free(all);
}

void plot_redraw(Plot *p)
{
    Display *dpy;
    Dimension w, h;
    TData t[MAXTRACE];
    int k, legend_h;

    if (!p || !p->canvas || !XtIsRealized(p->canvas)) return;
    dpy = XtDisplay(p->canvas);
    if (!pgc) pgc = XCreateGC(dpy, XtWindow(p->canvas), 0, NULL);
    XtVaGetValues(p->canvas, XmNwidth, &w, XmNheight, &h, NULL);
    if (w < 10 || h < 10) return;
    if (!p->pix || p->pw != w || p->ph != h) {
        if (p->pix) XFreePixmap(dpy, p->pix);
        p->pix = XCreatePixmap(dpy, XtWindow(p->canvas), w, h,
                               DefaultDepthOfScreen(XtScreen(p->canvas)));
        p->pw = w;
        p->ph = h;
    }
    {
        Pixel bg;                   /* resource plotCanvas.background */
        XtVaGetValues(p->canvas, XmNbackground, &bg, NULL);
        XSetForeground(dpy, pgc, bg);
    }
    XFillRectangle(dpy, p->pix, pgc, 0, 0, w, h);

    for (k = 0; k < p->ntrace; k++) tdata_eval(p, p->trace[k], &t[k]);

    legend_h = 10 + p->ntrace * 14;
    if (p->type == PT_TABLE) {
        p->px0 = 10; p->py0 = 6; p->px1 = w - 10; p->py1 = h - 6;
        draw_table(p, t, p->ntrace);
    } else {
        legend_h = 10 + draw_legend(p, t, p->ntrace, 12, 14) * 14;
        if (p->type == PT_RECT) {
            p->px0 = 72; p->px1 = w - 18;
            p->py0 = legend_h + 8; p->py1 = h - 40;
        } else {
            p->px0 = 30; p->px1 = w - 30;
            p->py0 = legend_h + 10; p->py1 = h - 20;
        }
        if (p->px1 - p->px0 < 40 || p->py1 - p->py0 < 40) {
            /* too small */
        } else if (p->type == PT_RECT) draw_rect(p, t, p->ntrace);
        else draw_circular(p, t, p->ntrace, p->type == PT_SMITH);
        if (!p->ntrace) {
            XSetForeground(dpy, pgc, color("#808080"));
            dstr(p, w / 2, h / 2, "no traces - press TRACES", 1);
        }
    }
    for (k = 0; k < p->ntrace; k++) tdata_free(&t[k]);
    XCopyArea(dpy, p->pix, XtWindow(p->canvas), pgc, 0, 0, w, h, 0, 0);
}

void plots_redraw_all(void)
{
    Plot *p;
    for (p = D->plots; p; p = p->next) plot_redraw(p);
}

/* ------------------------------------------------------------------ */
/* interaction                                                        */
/* ------------------------------------------------------------------ */
/* one more marker, the oldest is dropped when they are full          */
static void marker_put(Plot *p, int k, int i)
{
    if (p->nmark == MAXMARKER) {
        memmove(p->mark, p->mark + 1, (MAXMARKER - 1) * sizeof(Marker));
        p->nmark--;
        if (p->msel >= 0) p->msel--;       /* the selection follows the
                                              markers; -1 when the one
                                              it pointed at was dropped */
    }
    p->mark[p->nmark].trace = k;
    p->mark[p->nmark].idx = i;
    p->nmark++;
}

static void add_marker(Plot *p, int mx, int my)
{
    TData t[MAXTRACE];
    int k, i, bt = -1, bi = -1;
    double bd = 1e18;
    for (k = 0; k < p->ntrace; k++) tdata_eval(p, p->trace[k], &t[k]);
    for (k = 0; k < p->ntrace; k++) {
        if (!t[k].ok) continue;
        for (i = 0; i < t[k].n; i++) {
            int x, y;
            double d;
            if (p->type == PT_RECT) {
                double yv = yval(&t[k], i);
                if (!isfinite(yv)) continue;
                x = tx(p, t[k].x[i]);
                y = ty(p, yv);
            } else
                gpt(p, t[k].y.re[i], t[k].y.im[i],
                    p->type == PT_SMITH ? 1.0 : p->cy1, &x, &y);
            d = (double)(x - mx) * (x - mx) + (double)(y - my) * (y - my);
            if (d < bd) { bd = d; bt = k; bi = i; }
        }
    }
    for (k = 0; k < p->ntrace; k++) tdata_free(&t[k]);
    if (bt < 0) return;
    marker_put(p, bt, bi);
    p->msel = -1;                   /* the selection is what was picked up,
                                       not what was just added */
    plot_redraw(p);
}

/* the marker under the pointer, -1: none (within 12 px of it) */
static int marker_at(Plot *p, int mx, int my)
{
    TData t[MAXTRACE];
    int k, i, best = -1;
    double bd = 12.0 * 12.0;

    if (p->type == PT_TABLE || !p->nmark || !p->ntrace) return -1;
    for (k = 0; k < p->ntrace; k++) tdata_eval(p, p->trace[k], &t[k]);
    for (i = 0; i < p->nmark; i++) {
        int x, y;
        double d;
        if (!marker_xy(p, t, p->mark[i].trace, p->mark[i].idx, &x, &y))
            continue;
        d = (double)(x - mx) * (x - mx) + (double)(y - my) * (y - my);
        if (d < bd) { bd = d; best = i; }
    }
    for (k = 0; k < p->ntrace; k++) tdata_free(&t[k]);
    return best;
}

/* drag the selected marker to the nearest point of its own trace */
static void move_marker(Plot *p, int mx, int my)
{
    TData t;
    int k, i, bi = -1;
    double bd = 1e18;

    if (p->msel < 0 || p->msel >= p->nmark) return;
    k = p->mark[p->msel].trace;
    if (k < 0 || k >= p->ntrace) return;
    tdata_eval(p, p->trace[k], &t);
    if (t.ok)
        for (i = 0; i < t.n; i++) {
            int x, y;
            double d;
            if (p->type == PT_RECT) {
                double yv = yval(&t, i);
                if (!isfinite(yv)) continue;
                x = tx(p, t.x[i]);
                y = ty(p, yv);
            } else
                gpt(p, t.y.re[i], t.y.im[i],
                    p->type == PT_SMITH ? 1.0 : p->cy1, &x, &y);
            d = (double)(x - mx) * (x - mx) + (double)(y - my) * (y - my);
            if (d < bd) { bd = d; bi = i; }
        }
    tdata_free(&t);
    if (bi >= 0 && bi != p->mark[p->msel].idx) {
        p->mark[p->msel].idx = bi;
        plot_redraw(p);
    }
}

/* ------------------------------------------------------------------ */
/* marker functions: Min, Max, 3 dB bandwidth                          */
/* ------------------------------------------------------------------ */
static int ci_substr(const char *s, const char *sub)
{
    size_t n = strlen(sub);
    for (; *s; s++)
        if (!strncasecmp(s, sub, n)) return 1;
    return 0;
}

/* the level of a sample in dB: a trace of magnitudes (Smith, polar) is
   converted, db(...) and log10(...) traces are already levels, anything
   else is a linear value */
static double level_db(const TData *t, const char *expr, int i)
{
    double v;
    if (!t->ok || i < 0 || i >= t->n) return NAN;
    if (t->y.iscomplex) {
        v = hypot(t->y.re[i], t->y.im[i]);
        return v > 0 ? 20 * log10(v) : NAN;
    }
    v = t->y.re[i];
    while (isspace((unsigned char)*expr)) expr++;
    if (!strncasecmp(expr, "db(", 3) || ci_substr(expr, "log10")) return v;
    return v > 0 ? 20 * log10(v) : NAN;
}

/* the trace the marker functions work on: the one of the last marker,
   else the first trace of the display */
static int marker_trace(const Plot *p)
{
    int k = p->nmark ? p->mark[p->nmark - 1].trace : 0;
    return (k >= 0 && k < p->ntrace) ? k : 0;
}

static void marker_action(Plot *p, const char *act)
{
    TData t;
    int k, i, best = -1;
    const char *expr;
    char xs[48];

    if (p->type == PT_TABLE) { status("markers: not on a table"); return; }
    if (!p->ntrace) { status("no trace in this display"); return; }
    k = marker_trace(p);
    tdata_eval(p, p->trace[k], &t);
    if (!t.ok || t.n < 1) {
        status("%s", t.err[0] ? t.err : "no data");
        tdata_free(&t);
        return;
    }
    pick_dataset(p, t.label, &expr);

    if (!strcmp(act, "min") || !strcmp(act, "max")) {
        int wantmax = act[1] == 'a';
        double bv = wantmax ? -HUGE_VAL : HUGE_VAL, v;
        for (i = 0; i < t.n; i++) {
            v = yval(&t, i);
            if (!isfinite(v)) continue;
            if (p->type == PT_RECT) {          /* of the part in view */
                int px = tx(p, t.x[i]);
                if (px < p->px0 || px > p->px1) continue;
            }
            if ((wantmax && v > bv) || (!wantmax && v < bv)) { bv = v; best = i; }
        }
        if (best < 0) {
            status("no %s in the trace", wantmax ? "maximum" : "minimum");
            tdata_free(&t);
            return;
        }
        marker_put(p, k, best);
        if (bv == 0) bv = 0;               /* no "-0" in the message */
        fmt_eng(t.x[best], scale_unit(scale_name(&t)), xs, sizeof xs);
        status("%s %s: %.6g", wantmax ? "max" : "min", xs, bv);
        plot_redraw(p);
        tdata_free(&t);
        return;
    }

    if (!strcmp(act, "bw")) {
        int imax = -1, li = -1, ri = -1, refi = -1;
        double peak = -HUGE_VAL, ref, target, v;
        char a[48], b[48], c[48], msg[256];
        const char *u = scale_unit(scale_name(&t));

        for (i = 0; i < t.n; i++) {
            v = level_db(&t, expr, i);
            if (isfinite(v) && v > peak) { peak = v; imax = i; }
        }
        if (imax < 0) {
            status("%s: no level to measure a bandwidth from", t.label);
            tdata_free(&t);
            return;
        }
        /* the reference: the last marker on this trace, else the peak */
        for (i = p->nmark - 1; i >= 0; i--)
            if (p->mark[i].trace == k) { refi = p->mark[i].idx; break; }
        if (refi < 0) refi = imax;
        ref = level_db(&t, expr, refi);
        if (!isfinite(ref)) { refi = imax; ref = peak; }
        if (ref == 0) ref = 0;             /* no "-0 dB" in the message */
        target = ref - 3;
        /* out from the reference to the two points 3 dB below it */
        for (i = refi; i > 0 && level_db(&t, expr, i - 1) > target; i--)
            ;
        if (i > 0) li = i - 1;
        for (i = refi; i < t.n - 1 && level_db(&t, expr, i + 1) > target; i++)
            ;
        if (i < t.n - 1) ri = i + 1;
        if (li < 0 && ri < 0) {
            status("3 dB from %.4g dB: the trace stays above it", ref);
            tdata_free(&t);
            return;
        }
        if (li >= 0) marker_put(p, k, li);
        if (ri >= 0) marker_put(p, k, ri);
        fmt_eng(li >= 0 ? t.x[li] : 0, u, a, sizeof a);
        fmt_eng(ri >= 0 ? t.x[ri] : 0, u, b, sizeof b);
        if (li >= 0 && ri >= 0) fmt_eng(t.x[ri] - t.x[li], u, c, sizeof c);
        snprintf(msg, sizeof msg, "3 dB from %.4g dB: %s .. %s%s%s", ref,
                 li >= 0 ? a : "not reached", ri >= 0 ? b : "not reached",
                 (li >= 0 && ri >= 0) ? ", bandwidth " : "",
                 (li >= 0 && ri >= 0) ? c : "");
        status("%s", msg);
        plot_redraw(p);
        tdata_free(&t);
        return;
    }
    tdata_free(&t);
}

/* MARKER > SWR circle ... : the value of the circle on a Smith chart */
static int plot_is_open(Plot *p)
{
    Plot *o;
    for (o = D->plots; o; o = o->next)
        if (o == p) return 1;
    return 0;
}

static void swr_set(const char *s, void *data)
{
    Plot *p = data;
    double v = 0;
    if (!p || !plot_is_open(p)) return;
    while (isspace((unsigned char)*s)) s++;
    if (*s && !parse_value(s, &v)) {
        status("SWR circle: cannot read \"%s\"", s);
        return;
    }
    if (v < 0 || v > 999 || (v > 0 && v < 1)) {
        status("SWR circle: enter a value of 1 or more (0 removes it)");
        return;
    }
    p->swr = v;
    if (v > 1 && p->type != PT_SMITH)
        status("SWR %g circle set: switch this display to SMITH to draw it", v);
    else if (v > 1)
        status("SWR %g circle", v);
    else
        status("SWR circle removed");
    D->modified = 1;
    plot_redraw(p);
}

static void swr_prompt(Plot *p)
{
    char buf[32];
    snprintf(buf, sizeof buf, "%g", p->swr >= 1 ? p->swr : 2.0);
    dlg_prompt("SWR CIRCLE", "Voltage standing wave ratio:", buf, swr_set, p);
}


static Time plot_last_click;
static Plot *plot_last_plot;
static int plot_last_x, plot_last_y;

static void canvas_event(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    Plot *p = cd;
    (void)w; (void)cont;
    switch (ev->type) {
    case ButtonPress:
        current = p;
        mdi_raise(p->win);
        if (ev->xbutton.button == 4 || ev->xbutton.button == 5) {
            if (p->type == PT_TABLE) {
                p->tablescroll += ev->xbutton.button == 4 ? -5 : 5;
                if (p->tablescroll < 0) p->tablescroll = 0;
                plot_redraw(p);
            }
            return;
        }
        if (ev->xbutton.button == 3) {
            if (p->nmark) {
                p->nmark--;
                if (p->msel >= p->nmark) p->msel = -1;
                plot_redraw(p);
            }
            return;
        }
        if (ev->xbutton.button != 1) return;
        if (plot_last_plot == p && ev->xbutton.time - plot_last_click < 350 &&
            abs(ev->xbutton.x - plot_last_x) < 4 &&
            abs(ev->xbutton.y - plot_last_y) < 4) {
            plot_last_click = 0;
            p->rb_active = 0;
            dlg_traces(p);
            return;
        }
        plot_last_click = ev->xbutton.time;
        plot_last_plot = p;
        plot_last_x = ev->xbutton.x;
        plot_last_y = ev->xbutton.y;
        if (p->type != PT_TABLE) {          /* pick up a marker to drag it */
            int m = marker_at(p, ev->xbutton.x, ev->xbutton.y);
            if (m >= 0) {
                p->msel = m;
                p->mdrag = 1;
                plot_redraw(p);
                break;
            }
        }
        if (p->type == PT_RECT) {
            p->rb_active = 1;
            p->rbx0 = p->rbx1 = ev->xbutton.x;
            p->rby0 = p->rby1 = ev->xbutton.y;
        } else if (p->type != PT_TABLE)
            add_marker(p, ev->xbutton.x, ev->xbutton.y);
        break;
    case MotionNotify:
        if (p->mdrag)
            move_marker(p, ev->xmotion.x, ev->xmotion.y);
        else if (p->rb_active) {
            p->rbx1 = ev->xmotion.x;
            p->rby1 = ev->xmotion.y;
            plot_redraw(p);
        }
        if (p->type == PT_RECT && p->px1 > p->px0) {
            char buf[96], a[40], b[40];
            fmt_tick(inv_tx(p, ev->xmotion.x), (p->cx1 - p->cx0) / 1000,
                     fmax(fabs(p->cx0), fabs(p->cx1)), a, sizeof a);
            fmt_tick(inv_ty(p, ev->xmotion.y), (p->cy1 - p->cy0) / 1000,
                     fmax(fabs(p->cy0), fabs(p->cy1)), b, sizeof b);
            snprintf(buf, sizeof buf, "x: %s  y: %s", a, b);
            set_coords(buf);
        }
        break;
    case ButtonRelease:
        if (ev->xbutton.button != 1) break;
        if (p->mdrag) { p->mdrag = 0; break; }
        if (!p->rb_active) break;
        p->rb_active = 0;
        if (abs(p->rbx1 - p->rbx0) > 6 && abs(p->rby1 - p->rby0) > 6) {
            double x0 = inv_tx(p, p->rbx0), x1 = inv_tx(p, p->rbx1);
            double y0 = inv_ty(p, p->rby0), y1 = inv_ty(p, p->rby1);
            p->xmin = x0 < x1 ? x0 : x1; p->xmax = x0 < x1 ? x1 : x0;
            p->ymin = y0 < y1 ? y0 : y1; p->ymax = y0 < y1 ? y1 : y0;
            p->autoscale = 0;
            status("zoomed; press AUTO to restore");
            plot_redraw(p);
        } else
            add_marker(p, ev->xbutton.x, ev->xbutton.y);
        break;
    }
}

static void expose_cb(Widget w, XtPointer cd, XtPointer cb)
{
    Plot *p = cd;
    (void)w; (void)cb;
    if (p->pix && p->pw > 0) {
        Dimension ww, hh;
        XtVaGetValues(p->canvas, XmNwidth, &ww, XmNheight, &hh, NULL);
        if (ww == p->pw && hh == p->ph) {
            XCopyArea(XtDisplay(p->canvas), p->pix, XtWindow(p->canvas), pgc,
                      0, 0, p->pw, p->ph, 0, 0);
            return;
        }
    }
    plot_redraw(p);
}

static void resize_cb(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cb;
    plot_redraw((Plot *)cd);
}

static void csv_cb(const char *fn, void *d)
{
    plot_export_csv((Plot *)d, fn);
}

void plot_csv_dialog(Plot *p)
{
    dlg_file("EXPORT CSV", "*.csv", 1, csv_cb, p);
}

static void btn_cb(Widget w, XtPointer cd, XtPointer cb)
{
    Plot *p;
    const char *a = cd;
    (void)cb;
    XtVaGetValues(w, XmNuserData, &p, NULL);
    current = p;
    if (!strcmp(a, "traces")) dlg_traces(p);
    else if (!strcmp(a, "axes")) dlg_axes(p);
    else if (!strcmp(a, "auto")) { p->autoscale = 1; p->tablescroll = 0; plot_redraw(p); }
    else if (!strcmp(a, "clrmk")) {
        p->nmark = 0;
        p->msel = -1;
        p->mdrag = 0;
        plot_redraw(p);
    }
    else if (!strcmp(a, "csv")) plot_csv_dialog(p);
    else if (!strcmp(a, "min") || !strcmp(a, "max") || !strcmp(a, "bw"))
        marker_action(p, a);
    else if (!strcmp(a, "swr")) swr_prompt(p);
}

static void type_cb(Widget w, XtPointer cd, XtPointer cb)
{
    Plot *p;
    (void)cb;
    XtVaGetValues(w, XmNuserData, &p, NULL);
    p->type = (PlotType)(long)cd;
    p->nmark = 0;
    p->msel = -1;
    p->mdrag = 0;
    D->modified = 1;
    plot_redraw(p);
}

static void plot_win_close(MdiWin *m, void *d)
{
    (void)m;
    plot_close((Plot *)d);
    D->modified = 1;
    update_title();
}

void plot_close(Plot *p)
{
    if (p->win) {
        if (p->pix) XFreePixmap(XtDisplay(toplevel), p->pix);
        mdi_destroy(p->win);
    }
    if (current == p) current = NULL;
    plot_free(p);
}

static Widget pbutton(Widget parent, const char *label, const char *act, Plot *p)
{
    Widget b = XtVaCreateManagedWidget("plotButton", xmPushButtonWidgetClass,
                                       parent, XmNuserData, p,
                                       XmNtraversalOn, False,
                                       XtVaTypedArg, XmNlabelString, XmRString,
                                       label, (int)strlen(label) + 1, NULL);
    XtAddCallback(b, XmNactivateCallback, btn_cb, (XtPointer)act);
    return b;
}

/* the MARKER menu of a display, posted by its button like the command bar */
static void mk_post(Widget w, XtPointer cd, XtPointer cb)
{
    (void)cb;
    popup_menu_at_widget((Widget)cd, w);
}

static void plot_marker_menu(Widget parent, Plot *p)
{
    static const char *lab[7] = { "Min", "Max", "3 dB bandwidth", NULL,
                                  "SWR circle...", NULL, "Clear markers" };
    static const char *act[7] = { "min", "max", "bw", NULL, "swr", NULL,
                                  "clrmk" };
    Widget b, pull;
    int i;

    b = XtVaCreateManagedWidget("plotButton", xmPushButtonWidgetClass, parent,
                                XmNuserData, p, XmNtraversalOn, False,
                                XtVaTypedArg, XmNlabelString, XmRString,
                                "MARKER", 7, NULL);
    pull = XmCreatePopupMenu(b, "mkMenu", NULL, 0);
    XtVaSetValues(pull, XmNpopupEnabled, XmPOPUP_DISABLED, NULL);
    for (i = 0; i < 7; i++) {
        Widget it;
        if (!lab[i]) {
            XtVaCreateManagedWidget("mkSep", xmSeparatorGadgetClass, pull,
                                    NULL);
            continue;
        }
        it = XtVaCreateManagedWidget("mkItem", xmPushButtonGadgetClass, pull,
                                     XtVaTypedArg, XmNlabelString, XmRString,
                                     lab[i], (int)strlen(lab[i]) + 1,
                                     XmNuserData, p, NULL);
        XtAddCallback(it, XmNactivateCallback, btn_cb, (XtPointer)act[i]);
    }
    XtAddCallback(b, XmNactivateCallback, mk_post, pull);
}

static void plot_title(Plot *p, char *title, int n)
{
    const char *fn = D->filename[0] ? D->filename : "untitled";
    const char *b = strrchr(fn, '/');
    char nm[96];
    strlcpy0(nm, b ? b + 1 : fn, sizeof nm);
    if (strlen(nm) > 4 && !strcmp(nm + strlen(nm) - 4, ".dsn"))
        nm[strlen(nm) - 4] = 0;
    snprintf(title, n, "[rw] %s: %s", nm, p->name);
}

void plots_update_titles(void)
{
    Plot *p;
    char title[160];
    for (p = D->plots; p; p = p->next)
        if (p->win) {
            plot_title(p, title, sizeof title);
            mdi_set_title(p->win, title);
        }
}

void plot_open(Plot *p)
{
    char title[160];
    Widget rc, pull, opt, it;
    static const char *types[] = { "RECT", "SMITH", "POLAR", "TABLE" };
    Arg args[2];
    int i;

    if (p->win) { mdi_raise(p->win); return; }
    plot_title(p, title, sizeof title);
    p->win = mdi_create(title, p->gx, p->gy, p->gw, p->gh, plot_win_close, p);

    rc = XtVaCreateManagedWidget("plotBar", xmRowColumnWidgetClass, p->win->work,
                                 XmNorientation, XmHORIZONTAL,
                                 XmNspacing, 2, XmNmarginHeight, 1,
                                 XmNmarginWidth, 1,
                                 XmNtopAttachment, XmATTACH_FORM,
                                 XmNleftAttachment, XmATTACH_FORM,
                                 XmNrightAttachment, XmATTACH_FORM, NULL);
    pbutton(rc, "TRACES", "traces", p);
    pbutton(rc, "AXES", "axes", p);
    pbutton(rc, "AUTO", "auto", p);
    pbutton(rc, "CLR MKR", "clrmk", p);
    plot_marker_menu(rc, p);
    pbutton(rc, "CSV", "csv", p);
    pull = XmCreatePulldownMenu(rc, "typePull", NULL, 0);
    for (i = 0; i < 4; i++) {
        it = XtVaCreateManagedWidget("typeItem", xmPushButtonGadgetClass, pull,
                                     XmNuserData, p,
                                     XtVaTypedArg, XmNlabelString, XmRString,
                                     types[i], (int)strlen(types[i]) + 1, NULL);
        XtAddCallback(it, XmNactivateCallback, type_cb, (XtPointer)(long)i);
        if (i == (int)p->type) XtVaSetValues(pull, XmNmenuHistory, it, NULL);
    }
    XtSetArg(args[0], XmNsubMenuId, pull);
    opt = XmCreateOptionMenu(rc, "typeOpt", args, 1);
    XtUnmanageChild(XmOptionLabelGadget(opt));
    XtVaSetValues(opt, XmNmarginHeight, 0, NULL);
    XtManageChild(opt);
    p->typemenu = opt;

    p->canvas = XtVaCreateManagedWidget("plotCanvas", xmDrawingAreaWidgetClass,
                                        p->win->work,
                                        XmNtopAttachment, XmATTACH_WIDGET,
                                        XmNtopWidget, rc,
                                        XmNleftAttachment, XmATTACH_FORM,
                                        XmNrightAttachment, XmATTACH_FORM,
                                        XmNbottomAttachment, XmATTACH_FORM,
                                        XmNmarginWidth, 0, XmNmarginHeight, 0,
                                        NULL);
    XtAddCallback(p->canvas, XmNexposeCallback, expose_cb, p);
    XtAddCallback(p->canvas, XmNresizeCallback, resize_cb, p);
    XtAddEventHandler(p->canvas, ButtonPressMask | ButtonReleaseMask |
                      PointerMotionMask, False, canvas_event, p);
    p->pix = 0;
    mdi_show(p->win);
    current = p;
    plot_redraw(p);
}

void plot_create_new(void)
{
    Plot *p = plot_new();
    Dataset *d;
    /* sensible defaults from available data */
    for (d = datasets; d; d = d->next) {
        if (!strcmp(d->analysis, "sp")) {
            int np = 0, i;
            for (i = 0; i < d->nvars; i++)
                if (!strncasecmp(d->vname[i], "v(s_", 4) ||
                    !strncasecmp(d->vname[i], "s_", 2)) np++;
            strcpy(p->trace[p->ntrace++], "db(S11)");
            if (np >= 4) strcpy(p->trace[p->ntrace++], "db(S21)");
            break;
        }
    }
    D->modified = 1;
    update_title();
    plot_open(p);
    if (!p->ntrace) dlg_traces(p);
}

/* new display showing an imported data file */
void plot_create_for_dataset(const Dataset *ds)
{
    Plot *p = plot_new();
    strlcpy0(p->dataset, ds->name, sizeof p->dataset);
    snprintf(p->name, sizeof p->name, "DATA %.26s", ds->name);
    if (ds->nports == 1) {
        p->type = PT_SMITH;
        strcpy(p->trace[p->ntrace++], "S11");
    } else {
        p->type = PT_RECT;
        strcpy(p->trace[p->ntrace++], "db(S11)");
        strcpy(p->trace[p->ntrace++], "db(S21)");
        strcpy(p->trace[p->ntrace++], "db(S12)");
        strcpy(p->trace[p->ntrace++], "db(S22)");
    }
    D->modified = 1;
    update_title();
    plot_open(p);
}

void plot_export_csv(Plot *p, const char *fname)
{
    TData t[MAXTRACE];
    FILE *f;
    int k, i, n = 0;
    const TData *ref = NULL;
    for (k = 0; k < p->ntrace; k++) {
        tdata_eval(p, p->trace[k], &t[k]);
        if (t[k].ok && !ref) ref = &t[k];
    }
    if (!ref) {
        dlg_error("no valid trace data to export");
        goto done;
    }
    f = fopen(fname, "w");
    if (!f) { dlg_error("cannot write file"); goto done; }
    fprintf(f, "\"%s\"", scale_name(ref));
    for (k = 0; k < p->ntrace; k++) {
        if (!t[k].ok) continue;
        if (t[k].y.iscomplex)
            fprintf(f, ",\"re(%s)\",\"im(%s)\"", t[k].label, t[k].label);
        else
            fprintf(f, ",\"%s\"", t[k].label);
    }
    fprintf(f, "\n");
    n = ref->n;
    for (i = 0; i < n; i++) {
        fprintf(f, "%.10g", ref->x[i]);
        for (k = 0; k < p->ntrace; k++) {
            if (!t[k].ok) continue;
            if (i >= t[k].n) { fprintf(f, t[k].y.iscomplex ? ",," : ","); continue; }
            if (t[k].y.iscomplex)
                fprintf(f, ",%.10g,%.10g", t[k].y.re[i], t[k].y.im[i]);
            else
                fprintf(f, ",%.10g", t[k].y.re[i]);
        }
        fprintf(f, "\n");
    }
    fclose(f);
    status("%d rows written to %s", n, fname);
done:
    for (k = 0; k < p->ntrace; k++) tdata_free(&t[k]);
}
