/*
 * xMDS - symbol.c : rendering of the component symbol vector language
 */
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include "xmds.h"

#define MAXPTS 64

static int parse_nums(const char *s, double *v, int max, const char **end)
{
    int n = 0;
    char *e;
    while (n < max) {
        double d = strtod(s, &e);
        if (e == s) break;
        v[n++] = d;
        s = e;
    }
    if (end) *end = s;
    return n;
}

typedef void (*PrimFn)(void *ctx, int cmd, double *v, int n,
                       char align, const char *text);

static void symbol_walk(const char *sym, PrimFn fn, void *ctx)
{
    char buf[4096], *save = NULL, *tok;
    if (!sym) return;
    strlcpy0(buf, sym, sizeof buf);
    for (tok = strtok_r(buf, ";", &save); tok; tok = strtok_r(NULL, ";", &save)) {
        double v[2 * MAXPTS];
        const char *p = tok, *e;
        int cmd, n;
        while (isspace((unsigned char)*p)) p++;
        if (!*p) continue;
        cmd = *p++;
        if (cmd == 't') {
            char align = 'l';
            n = parse_nums(p, v, 2, &e);
            if (n < 2) continue;
            while (isspace((unsigned char)*e)) e++;
            if (*e) align = *e++;
            while (*e == ' ') e++;
            fn(ctx, cmd, v, 2, align, e);
        } else {
            n = parse_nums(p, v, 2 * MAXPTS, NULL);
            fn(ctx, cmd, v, n, 0, NULL);
        }
    }
}

/* ---------------------------- extent ------------------------------ */
static void ext_add(double *bb, double x, double y)
{
    if (x < bb[0]) bb[0] = x;
    if (y < bb[1]) bb[1] = y;
    if (x > bb[2]) bb[2] = x;
    if (y > bb[3]) bb[3] = y;
}

static void ext_prim(void *ctx, int cmd, double *v, int n, char align,
                     const char *text)
{
    double *bb = ctx;
    int i;
    switch (cmd) {
    case 'l': case 'f': case 'r': case 'R':
        for (i = 0; i + 1 < n; i += 2) ext_add(bb, v[i], v[i + 1]);
        break;
    case 'c': case 'C': case 'a':
        if (n >= 3) {
            ext_add(bb, v[0] - v[2], v[1] - v[2]);
            ext_add(bb, v[0] + v[2], v[1] + v[2]);
        }
        break;
    case 't': {
        double w = strlen(text) * 0.55, x0 = v[0];
        if (align == 'c') x0 -= w / 2;
        else if (align == 'r') x0 -= w;
        ext_add(bb, x0, v[1] - 0.4);
        ext_add(bb, x0 + w, v[1] + 0.4);
        break;
    }
    }
}

void symbol_extent(const char *sym, double bb[4])
{
    bb[0] = bb[1] = 1e9;
    bb[2] = bb[3] = -1e9;
    symbol_walk(sym, ext_prim, bb);
    if (bb[0] > bb[2]) { bb[0] = bb[1] = -0.5; bb[2] = bb[3] = 0.5; }
}

/* ----------------------------- draw ------------------------------- */
typedef struct {
    Drawable dr;
    GC gc;
    double ox, oy, sc;
    int rot, mir, fontpx;
} DrawCtx;

static void tp(DrawCtx *c, double x, double y, XPoint *p)
{
    double tx, ty;
    xform_pt(c->rot, c->mir, x, y, &tx, &ty);
    p->x = (short)lrint(c->ox + tx * c->sc);
    p->y = (short)lrint(c->oy + ty * c->sc);
}

static void draw_prim(void *ctx, int cmd, double *v, int n, char align,
                      const char *text)
{
    DrawCtx *c = ctx;
    Display *dpy = XtDisplay(toplevel);
    XPoint pts[MAXPTS + 2];
    int i, np = 0;

    switch (cmd) {
    case 'l':
    case 'f':
        for (i = 0; i + 1 < n && np < MAXPTS; i += 2)
            tp(c, v[i], v[i + 1], &pts[np++]);
        if (np < 2) return;
        if (cmd == 'l')
            XDrawLines(dpy, c->dr, c->gc, pts, np, CoordModeOrigin);
        else {
            XFillPolygon(dpy, c->dr, c->gc, pts, np, Complex, CoordModeOrigin);
            pts[np] = pts[0];
            XDrawLines(dpy, c->dr, c->gc, pts, np + 1, CoordModeOrigin);
        }
        break;
    case 'r':
    case 'R':
        if (n < 4) return;
        tp(c, v[0], v[1], &pts[0]);
        tp(c, v[2], v[1], &pts[1]);
        tp(c, v[2], v[3], &pts[2]);
        tp(c, v[0], v[3], &pts[3]);
        pts[4] = pts[0];
        if (cmd == 'R')
            XFillPolygon(dpy, c->dr, c->gc, pts, 4, Convex, CoordModeOrigin);
        XDrawLines(dpy, c->dr, c->gc, pts, 5, CoordModeOrigin);
        break;
    case 'c':
    case 'C': {
        int r;
        if (n < 3) return;
        tp(c, v[0], v[1], &pts[0]);
        r = (int)lrint(v[2] * c->sc);
        if (r < 1) r = 1;
        if (cmd == 'C')
            XFillArc(dpy, c->dr, c->gc, pts[0].x - r, pts[0].y - r,
                     2 * r, 2 * r, 0, 360 * 64);
        XDrawArc(dpy, c->dr, c->gc, pts[0].x - r, pts[0].y - r,
                 2 * r, 2 * r, 0, 360 * 64);
        break;
    }
    case 'a': {
        int k, nseg = 12;
        if (n < 5) return;
        for (k = 0; k <= nseg; k++) {
            double a = (v[3] + v[4] * k / nseg) * M_PI / 180.0;
            tp(c, v[0] + v[2] * cos(a), v[1] - v[2] * sin(a), &pts[np++]);
        }
        XDrawLines(dpy, c->dr, c->gc, pts, np, CoordModeOrigin);
        break;
    }
    case 't': {
        XFontStruct *fs = font_get(c->fontpx);
        int w, len = (int)strlen(text);
        tp(c, v[0], v[1], &pts[0]);
        XSetFont(dpy, c->gc, fs->fid);
        w = XTextWidth(fs, text, len);
        if (align == 'c') pts[0].x -= w / 2;
        else if (align == 'r') pts[0].x -= w;
        XDrawString(dpy, c->dr, c->gc, pts[0].x,
                    pts[0].y + (fs->ascent - fs->descent) / 2, text, len);
        break;
    }
    }
}

void symbol_draw(Drawable dr, GC gc, const char *sym, double ox, double oy,
                 double scale, int rot, int mir, int fontpx)
{
    DrawCtx c;
    c.dr = dr; c.gc = gc; c.ox = ox; c.oy = oy; c.sc = scale;
    c.rot = rot; c.mir = mir; c.fontpx = fontpx;
    symbol_walk(sym, draw_prim, &c);
}

Pixmap symbol_icon(const CompDef *d, int w, int h,
                   unsigned long fg, unsigned long bg)
{
    Display *dpy = XtDisplay(toplevel);
    Window root = RootWindowOfScreen(XtScreen(toplevel));
    Pixmap pm = XCreatePixmap(dpy, root, w, h,
                              DefaultDepthOfScreen(XtScreen(toplevel)));
    GC gc = XCreateGC(dpy, pm, 0, NULL);
    double bw = d->bbox[2] - d->bbox[0], bh = d->bbox[3] - d->bbox[1];
    double sc, ox, oy;
    int fpx;

    XSetForeground(dpy, gc, bg);
    XFillRectangle(dpy, pm, gc, 0, 0, w, h);
    sc = (w - 6) / bw;
    if ((h - 6) / bh < sc) sc = (h - 6) / bh;
    if (sc > 9) sc = 9;
    ox = w / 2.0 - (d->bbox[0] + bw / 2) * sc;
    oy = h / 2.0 - (d->bbox[1] + bh / 2) * sc;
    fpx = (int)(sc * 0.9);
    if (fpx < 6) fpx = 6;
    if (fpx > 10) fpx = 10;
    XSetForeground(dpy, gc, fg);
    XSetLineAttributes(dpy, gc, 1, LineSolid, CapRound, JoinRound);
    symbol_draw(pm, gc, d->symbol, ox, oy, sc, 0, 0, fpx);
    XFreeGC(dpy, gc);
    return pm;
}
