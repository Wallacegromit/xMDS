/*
 * xMDS - netlist.c : connectivity extraction and ngspice deck writer
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdarg.h>
#include <math.h>
#include <limits.h>
#include <sys/stat.h>
#include "xmds.h"

#define C0 299792458.0

typedef struct {
    int  x, y;
    int  parent;
    int  gnd;
    int  npins;
    int  nopen;         /* pins that may stay open (coupled-line ends) */
    char label[NAMELEN];
} NPt;

static NPt *pts;
static int  npts, cappts;
static char (*names)[NAMELEN];   /* per point, valid for roots */

NodeAnnot *node_annot;
char       netlist_warning[256];   /* last netlist_generate() warning */
int        nnode_annot;

static int pt_get(int x, int y)
{
    int i;
    for (i = 0; i < npts; i++)
        if (pts[i].x == x && pts[i].y == y) return i;
    if (npts == cappts) {
        cappts = cappts ? cappts * 2 : 256;
        pts = realloc(pts, cappts * sizeof *pts);
    }
    memset(&pts[npts], 0, sizeof pts[npts]);
    pts[npts].x = x;
    pts[npts].y = y;
    pts[npts].parent = npts;
    return npts++;
}

static int find(int i)
{
    while (pts[i].parent != i) {
        pts[i].parent = pts[pts[i].parent].parent;
        i = pts[i].parent;
    }
    return i;
}

static void unite(int a, int b)
{
    a = find(a);
    b = find(b);
    if (a != b) pts[b].parent = a;
}

static int on_segment(const Wire *w, int x, int y)
{
    if (w->x1 == w->x2) {
        int lo = w->y1 < w->y2 ? w->y1 : w->y2;
        int hi = w->y1 < w->y2 ? w->y2 : w->y1;
        return x == w->x1 && y > lo && y < hi;
    }
    if (w->y1 == w->y2) {
        int lo = w->x1 < w->x2 ? w->x1 : w->x2;
        int hi = w->x1 < w->x2 ? w->x2 : w->x1;
        return y == w->y1 && x > lo && x < hi;
    }
    /* diagonal wire: exact collinearity test */
    {
        long cr = (long)(w->x2 - w->x1) * (y - w->y1) -
                  (long)(w->y2 - w->y1) * (x - w->x1);
        if (cr != 0) return 0;
        if (x < (w->x1 < w->x2 ? w->x1 : w->x2)) return 0;
        if (x > (w->x1 > w->x2 ? w->x1 : w->x2)) return 0;
        if (y < (w->y1 < w->y2 ? w->y1 : w->y2)) return 0;
        if (y > (w->y1 > w->y2 ? w->y1 : w->y2)) return 0;
        return !(x == w->x1 && y == w->y1) && !(x == w->x2 && y == w->y2);
    }
}

/* number of connections (pins, wire ends, wire pass-through) at x,y */
int netlist_point_info(int x, int y)
{
    int n = 0, k;
    Comp *c;
    Wire *w;
    for (c = D->comps; c; c = c->next)
        for (k = 0; k < c->def->npins; k++) {
            int px, py;
            comp_pin_pos(c, k, &px, &py);
            if (px == x && py == y) n++;
        }
    for (w = D->wires; w; w = w->next) {
        if (w->x1 == x && w->y1 == y) n++;
        if (w->x2 == x && w->y2 == y) n++;
        if (on_segment(w, x, y)) n += 2;
    }
    return n;
}

static int is_gnd_name(const char *s)
{
    return !strcmp(s, "0") || !strcasecmp(s, "gnd");
}

/* the pins of a component deactivated and shorted are one node in the
   simulation (not in the artwork) */
static int merge_shorts = 1;
static int nl_has_off;          /* a component is deactivated */

/* build point graph and node names; returns number of floating pins */
static int build_connectivity(void)
{
    Comp *c;
    Wire *w;
    int i, j, k, nfloat = 0, autonum = 1;

    npts = 0;
    for (c = D->comps; c; c = c->next)
        for (k = 0; k < c->def->npins; k++) {
            int px, py, id;
            comp_pin_pos(c, k, &px, &py);
            id = pt_get(px, py);
            pts[id].npins++;
            if (!strcmp(c->def->name, "MCLIN")) pts[id].nopen++;
            if (c->def->kind == CK_GROUND) pts[id].gnd = 1;
            if (c->def->kind == CK_NETLABEL) {
                const char *nm = comp_param(c, "Net");
                if (is_gnd_name(nm)) pts[id].gnd = 1;
                else strlcpy0(pts[id].label, nm, NAMELEN);
            }
        }
    for (w = D->wires; w; w = w->next)
        unite(pt_get(w->x1, w->y1), pt_get(w->x2, w->y2));
    for (i = 0; i < npts; i++)
        for (w = D->wires; w; w = w->next)
            if (on_segment(w, pts[i].x, pts[i].y))
                unite(i, pt_get(w->x1, w->y1));
    for (i = 0; i < npts; i++)
        if (pts[i].label[0])
            for (j = i + 1; j < npts; j++)
                if (!strcasecmp(pts[i].label, pts[j].label)) unite(i, j);
    if (merge_shorts)
        for (c = D->comps; c; c = c->next)
            if (c->disabled == 2 && c->def->kind == CK_NORMAL)
                for (k = 1; k < c->def->npins; k++) {
                    int x0, y0, x1, y1;
                    comp_pin_pos(c, 0, &x0, &y0);
                    comp_pin_pos(c, k, &x1, &y1);
                    unite(pt_get(x0, y0), pt_get(x1, y1));
                }

    /* propagate attributes to roots */
    for (i = 0; i < npts; i++) {
        int r = find(i);
        if (r == i) continue;
        if (pts[i].gnd) pts[r].gnd = 1;
        if (pts[i].label[0] && !pts[r].label[0])
            strlcpy0(pts[r].label, pts[i].label, NAMELEN);
    }
    names = realloc(names, (size_t)(npts > 0 ? npts : 1) * sizeof *names);
    for (i = 0; i < npts; i++) names[i][0] = 0;
    for (i = 0; i < npts; i++) {
        int r = find(i);
        if (names[r][0]) continue;
        if (pts[r].gnd) strcpy(names[r], "0");
        else if (pts[r].label[0]) {
            char *p;
            strlcpy0(names[r], pts[r].label, NAMELEN);
            for (p = names[r]; *p; p++)
                if (isspace((unsigned char)*p) || *p == '(' || *p == ')' ||
                    *p == ',' || *p == '=')
                    *p = '_';
        } else {
            for (;;) {
                char cand[NAMELEN];
                int clash = 0;
                snprintf(cand, sizeof cand, "n%d", autonum++);
                for (j = 0; j < npts; j++)
                    if (!strcasecmp(pts[j].label, cand)) clash = 1;
                if (!clash) { strcpy(names[r], cand); break; }
            }
        }
    }
    /* pin count per net for floating detection */
    {
        int *cnt = calloc((size_t)(npts > 0 ? npts : 1), sizeof(int));
        int *opn = calloc((size_t)(npts > 0 ? npts : 1), sizeof(int));
        for (i = 0; i < npts; i++) {
            cnt[find(i)] += pts[i].npins;
            opn[find(i)] += pts[i].nopen;
        }
        /* an open end of a coupled line is part of the design */
        for (i = 0; i < npts; i++)
            if (find(i) == i && cnt[i] == 1 && !opn[i] && !pts[i].gnd)
                nfloat++;
        free(cnt);
        free(opn);
    }
    /* node annotation points: one per net (first pin location) */
    free(node_annot);
    node_annot = calloc((size_t)(npts > 0 ? npts : 1), sizeof *node_annot);
    nnode_annot = 0;
    for (i = 0; i < npts; i++) {
        int r = find(i), dup = 0;
        if (pts[r].gnd || !pts[i].npins) continue;
        for (j = 0; j < nnode_annot; j++)
            if (!strcmp(node_annot[j].node, names[r])) { dup = 1; break; }
        if (dup) continue;
        node_annot[nnode_annot].x = pts[i].x;
        node_annot[nnode_annot].y = pts[i].y;
        strcpy(node_annot[nnode_annot].node, names[r]);
        nnode_annot++;
    }
    return nfloat;
}

void netlist_connectivity(void)
{
    build_connectivity();
}

/* a package wraps a component: its pins then connect to internal nodes */
static const Comp *pkg_comp;
static char        pkg_node[MAXPINS][NAMELEN + 16];

static const char *pin_node(const Comp *c, int pin)
{
    int x, y;
    if (c == pkg_comp && pin < MAXPINS && pkg_node[pin][0])
        return pkg_node[pin];
    comp_pin_pos(c, pin, &x, &y);
    return names[find(pt_get(x, y))];
}

static char spice_letter(const Comp *c)
{
    switch (c->def->kind) {
    case CK_PORT: return 'V';
    default: break;
    }
    if (c->def->spice) return (char)toupper((unsigned char)c->def->spice[0]);
    if (!strncmp(c->def->name, "TL", 2) || c->def->name[0] == 'M') return 'T';
    return 'X';
}

void netlist_spice_name(const Comp *c, char *out, int outlen)
{
    char L = spice_letter(c);
    if (toupper((unsigned char)c->name[0]) == L)
        snprintf(out, outlen, "%s", c->name);
    else
        snprintf(out, outlen, "%c_%s", L, c->name);
}

/* --------------------------------------------------------------- */
typedef struct { char *s; size_t len, cap; } SBuf;

static void sb_add(SBuf *b, const char *fmt, ...)
{
    va_list ap;
    int n;
    for (;;) {
        size_t room = b->cap - b->len;
        va_start(ap, fmt);
        n = vsnprintf(b->s ? b->s + b->len : NULL, b->s ? room : 0, fmt, ap);
        va_end(ap);
        if (b->s && (size_t)n < room) { b->len += n; return; }
        b->cap = (b->cap + n + 1) * 2;
        b->s = realloc(b->s, b->cap);
    }
}

static void numval(const char *v, char *out, int outlen)
{
    double d;
    while (isspace((unsigned char)*v)) v++;
    if (!*v) snprintf(out, outlen, "0");
    else if (parse_value(v, &d)) snprintf(out, outlen, "%.10g", d);
    else if (hier_eval(v, &d)) snprintf(out, outlen, "%.10g", d);
    else snprintf(out, outlen, "%s", v);
}

static double dval(const Comp *c, const char *p, double def)
{
    double d;
    if (hier_eval(comp_param(c, p), &d)) return d;
    return def;
}

static const char *model_override;   /* external .model name, or NULL */

static void expand_template(SBuf *b, const Comp *c)
{
    const char *t = c->def->spice;
    char sname[NAMELEN + 4];
    netlist_spice_name(c, sname, sizeof sname);
    /* the template begins with the device letter followed by %n */
    if (t[0] && t[1] == '%' && t[2] == 'n') t += 1;
    while (*t) {
        if (*t != '%') { sb_add(b, "%c", *t++); continue; }
        t++;
        if (*t == 'n') { sb_add(b, "%s", sname); t++; }
        else if (*t >= '1' && *t <= '8') {
            int k = *t - '1';
            sb_add(b, "%s", k < c->def->npins ? pin_node(c, k) : "0");
            t++;
        } else if (*t == 'm') {
            if (model_override) sb_add(b, "%s", model_override);
            else sb_add(b, "M_%s", sname);
            t++;
        }
        else if (*t == '{' || *t == '[') {
            char pn[NAMELEN], out[VALLEN + 16], close = *t == '{' ? '}' : ']';
            int raw = *t == '[', i = 0;
            t++;
            while (*t && *t != close && i < NAMELEN - 1) pn[i++] = *t++;
            pn[i] = 0;
            if (*t) t++;
            if (raw) sb_add(b, "%s", comp_param(c, pn));
            else {
                numval(comp_param(c, pn), out, sizeof out);
                sb_add(b, "%s", out);
            }
        } else if (*t == '%') { sb_add(b, "%%"); t++; }
    }
    sb_add(b, "\n");
}

static void model_card(SBuf *b, const Comp *c)
{
    char sname[NAMELEN + 4];
    int i;
    netlist_spice_name(c, sname, sizeof sname);
    sb_add(b, ".model M_%s %s(", sname, c->def->modtype);
    for (i = 0; i < c->def->nparams; i++) {
        char out[VALLEN + 16];
        const char *v = c->val[i];
        while (isspace((unsigned char)*v)) v++;
        if (!c->def->params[i].model || !*v) continue;
        numval(v, out, sizeof out);
        sb_add(b, " %s=%s", c->def->params[i].name, out);
    }
    sb_add(b, " )\n");
}

/* substrate of the parent design: it takes precedence over the MSUB of
   a sub-design, which applies when the sub-design is simulated alone
   (or when no level above has a substrate) */
static int    inh_msub;
static double inh_h, inh_er;

static void msub_params(double *h, double *er)
{
    Comp *c;
    *h = 0.635e-3;
    *er = 9.8;
    if (inh_msub) { *h = inh_h; *er = inh_er; return; }
    for (c = D->comps; c; c = c->next)
        if (c->def->kind == CK_MSUB) {
            *h = dval(c, "H", *h);
            *er = dval(c, "Er", *er);
            return;
        }
}

static int discontinuity(SBuf *b, const Comp *c, const char *sname);
static int spiral_or_rstub(SBuf *b, const Comp *c, const char *sname);
static int coupled_lines(SBuf *b, const Comp *c, const char *sname);
static int ms_shapes(SBuf *b, const Comp *c, const char *sname);

static int have_msub(void)
{
    Comp *c;
    for (c = D->comps; c; c = c->next)
        if (c->def->kind == CK_MSUB) return 1;
    return inh_msub;
}

static void tline(SBuf *b, const Comp *c)
{
    char sname[NAMELEN + 4];
    const char *n1 = pin_node(c, 0);
    const char *nm = c->def->name;
    int npin = c->def->npins;
    char far[NAMELEN + 16];
    char spec[256];

    netlist_spice_name(c, sname, sizeof sname);
    if (discontinuity(b, c, sname)) return;
    if (spiral_or_rstub(b, c, sname)) return;
    if (coupled_lines(b, c, sname)) return;
    if (ms_shapes(b, c, sname)) return;
    if (nm[0] == 'T') {     /* ideal: TLIN, TLOC, TLSC */
        char z[64], f[64];
        double e = dval(c, "E", 90.0);
        numval(comp_param(c, "Z"), z, sizeof z);
        numval(comp_param(c, "F"), f, sizeof f);
        snprintf(spec, sizeof spec, "Z0=%s F=%s NL=%.10g", z, f, e / 360.0);
    } else {                /* microstrip: MLIN, MLOC, MLSC */
        double h, er, z0, ee, w, l;
        msub_params(&h, &er);
        w = dval(c, "W", 0.6e-3);
        l = dval(c, "L", 10e-3);
        microstrip_analyze(w, h, er, &z0, &ee);
        snprintf(spec, sizeof spec, "Z0=%.8g TD=%.8g", z0, l * sqrt(ee) / C0);
        sb_add(b, "* %s: W=%g L=%g H=%g Er=%g -> Z0=%.4g Eeff=%.4g\n",
               c->name, w, l, h, er, z0, ee);
    }
    if (npin == 2) {
        sb_add(b, "%s %s 0 %s 0 %s\n", sname, n1, pin_node(c, 1), spec);
    } else if (strstr(nm, "SC")) {
        sb_add(b, "%s %s 0 0 0 %s\n", sname, n1, spec);
    } else {
        snprintf(far, sizeof far, "%s_open", sname);
        sb_add(b, "%s %s 0 %s 0 %s\n", sname, n1, far, spec);
        sb_add(b, "R%s_open %s 0 1e12\n", sname, far);
    }
}

/* microstrip discontinuities: lumped quasi-static equivalents */
static int discontinuity(SBuf *b, const Comp *c, const char *sname)
{
    const char *nm = c->def->name;
    double h, er, l1 = 0, l2 = 0, l3 = 0, cap = 0;
    char j[NAMELEN + 16];

    if (strcmp(nm, "MSTEP") && strcmp(nm, "BEND") && strcmp(nm, "MBEND") &&
        strcmp(nm, "MTEE") && strcmp(nm, "MGAP"))
        return 0;
    msub_params(&h, &er);
    if (!strcmp(nm, "MGAP")) {
        double w1 = dval(c, "W1", 0.6e-3), w2 = dval(c, "W2", 0.6e-3);
        double s = dval(c, "S", 0.1e-3), c1, c2, cs, wn, wx;
        if (w1 <= 0 || w2 <= 0 || s <= 0) {
            sb_add(b, "* %s: bad geometry (W1, W2 and S must be positive)\n",
                   c->name);
            sb_add(b, "C%s_s %s %s 1e-18\n", sname, pin_node(c, 0),
                   pin_node(c, 1));
            if (!netlist_warning[0])
                snprintf(netlist_warning, sizeof netlist_warning,
                         "warning: %s: bad gap geometry", c->name);
            return 1;
        }
        ms_gap(w1, w2, s, h, er, &c1, &c2, &cs);
        sb_add(b, "* %s: gap W1=%g W2=%g S=%g H=%g Er=%g -> C1=%.4g "
               "C2=%.4g Cs=%.4g\n", c->name, w1, w2, s, h, er, c1, c2, cs);
        wn = w1 < w2 ? w1 : w2; wx = w1 < w2 ? w2 : w1;
        if (wn / h < 0.1 || wn / h > 3 || s / h < 0.1 || s / h > 2 ||
            wx / wn > 3 || er < 6 || er > 13)
            if (!netlist_warning[0])
                snprintf(netlist_warning, sizeof netlist_warning,
                         "warning: %s: outside the gap model range "
                         "(0.1<=W/H<=3, 0.1<=S/H<=2, W2/W1<=3, 6<=Er<=13)",
                         c->name);
        sb_add(b, "C%s_s %s %s %.8g\n", sname, pin_node(c, 0),
               pin_node(c, 1), cs);
        sb_add(b, "C%s_1 %s 0 %.8g\n", sname, pin_node(c, 0), c1);
        sb_add(b, "C%s_2 %s 0 %.8g\n", sname, pin_node(c, 1), c2);
        return 1;
    }
    snprintf(j, sizeof j, "%s_j", sname);
    if (!strcmp(nm, "MSTEP")) {
        double w1 = dval(c, "W1", 1.2e-3), w2 = dval(c, "W2", 0.6e-3);
        ms_step(w1, w2, h, er, &l1, &l2, &cap);
        sb_add(b, "* %s: step W1=%g W2=%g H=%g Er=%g -> L1=%.4g L2=%.4g "
               "C=%.4g\n", c->name, w1, w2, h, er, l1, l2, cap);
    } else if (!strcmp(nm, "BEND") || !strcmp(nm, "MBEND")) {
        double w = dval(c, "W", 0.6e-3);
        int mit = !strcmp(nm, "MBEND");
        if (mit) ms_mbend(w, h, er, &l1, &cap);
        else ms_corner(w, h, er, &l1, &cap);
        l2 = l1;
        sb_add(b, "* %s: 90 deg %s bend W=%g H=%g Er=%g -> L=%.4g C=%.4g\n",
               c->name, mit ? "mitered" : "unmitered", w, h, er, l1, cap);
    } else {
        double w1 = dval(c, "W1", 0.6e-3), w2 = dval(c, "W2", 0.6e-3);
        double w3 = dval(c, "W3", 0.6e-3);
        ms_tee(w1, w2, w3, h, er, &l1, &l2, &l3, &cap);
        sb_add(b, "* %s: tee W1=%g W2=%g W3=%g H=%g Er=%g -> L1=%.4g "
               "L2=%.4g L3=%.4g C=%.4g\n", c->name, w1, w2, w3, h, er,
               l1, l2, l3, cap);
    }
    sb_add(b, "L%s_1 %s %s %.8g\n", sname, pin_node(c, 0), j, l1);
    sb_add(b, "L%s_2 %s %s %.8g\n", sname, j, pin_node(c, 1), l2);
    if (c->def->npins > 2)
        sb_add(b, "L%s_3 %s %s %.8g\n", sname, j, pin_node(c, 2), l3);
    if (cap != 0.0)
        sb_add(b, "C%s %s 0 %.8g\n", sname, j, cap);
    return 1;
}

/* ------------------------------------------------------------------
 * radial stub: a radial line has L ~ 1/r and C ~ r per unit length;
 * its telegrapher equation is Bessel's equation of order 0.  Following
 * March (IEEE MTT-33, 1985, as in the Qucs "March" MRSTUB model) the
 * line impedance is eta0*h/(alpha*r*sqrt(ee)), with ee the effective
 * permittivity of a microstrip of the equivalent width (ri+ro)sin(a/2).
 * The line is cut into RSTUB_NSEC sections with geometric spacing in r:
 * the cascade gives the Bessel solution (the resonance within 0.05 %)
 * and, being made of plain lines, works in every analysis.
 *
 * spiral inductor: series L and R(f), half of the trace capacitance to
 * the ground at each port (see spiral_calc in units.c).
 * ------------------------------------------------------------------ */
#define RSTUB_NSEC 40

/* March's effective permittivity of the radial stub (Hammerstad-Jensen
   form for the equivalent width) */
static double rstub_eeff(double ri, double ro, double al, double h, double er)
{
    double u = (ro + ri) * sin(al / 2) / h;
    double a = 1.0 + log((pow(u, 4) + pow(u / 52.0, 2)) / (pow(u, 4) + 0.432)) / 49.0
               + log(1.0 + pow(u / 18.1, 3)) / 18.7;
    double bb = 0.564 * pow((er - 0.9) / (er + 3.0), 0.053);
    return (er + 1.0) / 2.0 + (er - 1.0) / 2.0 * pow(1.0 + 10.0 / u, -a * bb);
}

static int spiral_or_rstub(SBuf *b, const Comp *c, const char *sname)
{
    const char *nm = c->def->name;
    double h, er;

    if (strcmp(nm, "MRSTUB") && strcmp(nm, "SPIRAL")) return 0;
    msub_params(&h, &er);
    if (!strcmp(nm, "MRSTUB")) {
        double ri = dval(c, "Ri", 0.5e-3), ro = dval(c, "Ro", 5e-3);
        double al = dval(c, "Alpha", 60.0) * M_PI / 180.0, q, r0, ee;
        const char *prev = pin_node(c, 0);
        char node[2][NAMELEN + 24];
        int i;
        if (ri <= 0 || ro <= ri || al <= 0 || al > M_PI) {
            sb_add(b, "* %s: bad geometry (need 0 < Ri < Ro, 0 < Alpha <= 180)\n",
                   c->name);
            sb_add(b, "R%s %s 0 1e12\n", sname, prev);
            if (!netlist_warning[0])
                snprintf(netlist_warning, sizeof netlist_warning,
                         "warning: %s: bad radial stub geometry", c->name);
            return 1;
        }
        sb_add(b, "* %s: radial stub Ri=%g Ro=%g Alpha=%g deg H=%g Er=%g, "
               "%d sections\n", c->name, ri, ro, al * 180.0 / M_PI, h, er,
               RSTUB_NSEC);
        ee = rstub_eeff(ri, ro, al, h, er);
        sb_add(b, "*   eps_eff=%.4g (March, equivalent width %.4g)\n", ee,
               (ro + ri) * sin(al / 2));
        q = pow(ro / ri, 1.0 / RSTUB_NSEC);
        r0 = ri;
        for (i = 0; i < RSTUB_NSEC; i++) {
            double r1 = r0 * q;
            /* parallel-plate radial line: Z = eta0 h / (alpha r sqrt(ee)) */
            double z0 = 376.730313668 * h / (al * sqrt(r0 * r1) * sqrt(ee));
            char *nx = node[i & 1];
            snprintf(nx, NAMELEN + 24, "%s_%d", sname, i + 1);
            sb_add(b, "T%s_%d %s 0 %s 0 Z0=%.8g TD=%.8g\n", sname, i + 1,
                   prev, nx, z0, (r1 - r0) * sqrt(ee) / C0);
            prev = nx;
            r0 = r1;
        }
        sb_add(b, "R%s_open %s 0 1e12\n", sname, prev);
        return 1;
    } else {
        SpiralResult r;
        const char *hgs = comp_param(c, "Hg"), *shape = comp_param(c, "Shape");
        double hg = h, t = dval(c, "T", 35e-6), sig = dval(c, "Sigma", 5.8e7);
        double n = dval(c, "N", 3);
        while (isspace((unsigned char)*hgs)) hgs++;
        if (*hgs && !parse_value(hgs, &hg)) hg = h;
        if (!spiral_calc(shape, n, dval(c, "Di", 1e-3), dval(c, "W", 0.25e-3),
                         dval(c, "S", 0.25e-3), t, sig, h, er, hg, &r)) {
            sb_add(b, "* %s: bad spiral (Shape square|hex|oct|circ, 1 <= N <= 60, "
                   "Di, W, T > 0)\n", c->name);
            sb_add(b, "R%s %s %s 1e12\n", sname, pin_node(c, 0), pin_node(c, 1));
            if (!netlist_warning[0])
                snprintf(netlist_warning, sizeof netlist_warning,
                         "warning: %s: bad spiral geometry", c->name);
            return 1;
        }
        sb_add(b, "* %s: %s spiral N=%g Do=%.4g Davg=%.4g length=%.4g Hg=%g "
               "Er=%g\n*   L(free)=%.4g x ground factor %.3f -> L=%.4g "
               "Rdc=%.4g C(ground)=%.4g\n", c->name, shape, n, r.dout, r.davg,
               r.len, hg, er, r.lfree, r.gfactor, r.l, r.rdc, r.cg);
        sb_add(b, "L%s %s %s_r %.8g\n", sname, pin_node(c, 0), sname, r.l);
        sb_add(b, "R%s %s_r %s r='%.8g*sqrt(1+%.8g*hertz)'\n", sname, sname,
               pin_node(c, 1), r.rdc, r.kcrowd * r.kcrowd * r.kskin);
        if (r.cg > 0) {
            sb_add(b, "C%s_1 %s 0 %.8g\n", sname, pin_node(c, 0), r.cg / 2);
            sb_add(b, "C%s_2 %s 0 %.8g\n", sname, pin_node(c, 1), r.cg / 2);
        }
        return 1;
    }
}

/* ------------------------------------------------------------------
 * coupled microstrip lines (MCLIN): pins 1-2 are strip 1, pins 4-3
 * strip 2 (pin 4 beside pin 1).  At each end a lossless mode converter
 * made of controlled sources gives
 *     V(strip 1) = Ve + Vo,  V(strip 2) = Ve - Vo,
 *     Ie = I1 + I2,          Io = I1 - I2,
 * and the even and odd modes travel on two ideal lines of impedance
 * Zle/2 and Zlo/2 (both strips in parallel), each with its own delay.
 * Works in every analysis.
 * ------------------------------------------------------------------ */
static void mode_converter(SBuf *b, const char *sn, const char *tag,
                           const char *p1, const char *p2,
                           const char *e, const char *o)
{
    /* strip 1: p1 = e + o */
    sb_add(b, "E%s_%s1 %s %s_%s1 %s 0 1\n", sn, tag, p1, sn, tag, e);
    sb_add(b, "E%s_%s2 %s_%s1 %s_%s2 %s 0 1\n", sn, tag, sn, tag, sn, tag, o);
    sb_add(b, "V%s_%s1 %s_%s2 0 0\n", sn, tag, sn, tag);
    /* strip 2: p2 = e - o */
    sb_add(b, "E%s_%s3 %s %s_%s3 %s 0 1\n", sn, tag, p2, sn, tag, e);
    sb_add(b, "E%s_%s4 %s_%s3 %s_%s4 %s 0 -1\n", sn, tag, sn, tag, sn, tag, o);
    sb_add(b, "V%s_%s2 %s_%s4 0 0\n", sn, tag, sn, tag);
    /* mode currents: Ie = I1 + I2, Io = I1 - I2 */
    sb_add(b, "F%s_%s1 0 %s V%s_%s1 1\n", sn, tag, e, sn, tag);
    sb_add(b, "F%s_%s2 0 %s V%s_%s2 1\n", sn, tag, e, sn, tag);
    sb_add(b, "F%s_%s3 0 %s V%s_%s1 1\n", sn, tag, o, sn, tag);
    sb_add(b, "F%s_%s4 %s 0 V%s_%s2 1\n", sn, tag, o, sn, tag);
    sb_add(b, "R%s_%se %s 0 1e9\nR%s_%so %s 0 1e9\n", sn, tag, e, sn, tag, o);
}

static int coupled_lines(SBuf *b, const Comp *c, const char *sname)
{
    double h, er, w, sp, l, zle, zlo, eee, eeo;
    char e1[NAMELEN + 16], o1[NAMELEN + 16], e2[NAMELEN + 16], o2[NAMELEN + 16];

    if (strcmp(c->def->name, "MCLIN")) return 0;
    msub_params(&h, &er);
    w = dval(c, "W", 0.6e-3);
    sp = dval(c, "S", 0.3e-3);
    l = dval(c, "L", 10e-3);
    mcoupled_analyze(w, sp, h, er, &zle, &zlo, &eee, &eeo);
    sb_add(b, "* %s: coupled lines W=%g S=%g L=%g H=%g Er=%g -> Z0e=%.4g "
           "Z0o=%.4g Eeff_e=%.4g Eeff_o=%.4g\n", c->name, w, sp, l, h, er,
           zle, zlo, eee, eeo);
    if (w / h < 0.1 || w / h > 10 || sp / h < 0.1 || sp / h > 10 || er > 18)
        if (!netlist_warning[0])
            snprintf(netlist_warning, sizeof netlist_warning,
                     "warning: %s: W/H or S/H outside 0.1..10, coupled line "
                     "formulas extrapolated", c->name);
    snprintf(e1, sizeof e1, "%s_e1", sname);
    snprintf(o1, sizeof o1, "%s_o1", sname);
    snprintf(e2, sizeof e2, "%s_e2", sname);
    snprintf(o2, sizeof o2, "%s_o2", sname);
    mode_converter(b, sname, "a", pin_node(c, 0), pin_node(c, 3), e1, o1);
    mode_converter(b, sname, "b", pin_node(c, 1), pin_node(c, 2), e2, o2);
    sb_add(b, "T%s_e %s 0 %s 0 Z0=%.8g TD=%.8g\n", sname, e1, e2, zle / 2,
           l * sqrt(eee) / C0);
    sb_add(b, "T%s_o %s 0 %s 0 Z0=%.8g TD=%.8g\n", sname, o1, o2, zlo / 2,
           l * sqrt(eeo) / C0);
    return 1;
}

/* ------------------------------------------------------------------
 * curved line, meander, taper and interdigital capacitor (MCURVE,
 * MEANDER, MTAPER, MICAP), built from ideal lines of the microstrip
 * Z0 / eps_eff and the bend models:
 *
 *   MCURVE   one line of the length of the centre line, Radius*Angle
 *   MEANDER  N runs of length L joined by U turns: bend, a line of the
 *            gap S, bend (square or mitered); the coupling between the
 *            runs is neglected
 *   MTAPER   Nseg sections; the width varies linearly (Shape lin) or the
 *            impedance exponentially (Shape exp) from W1 to W2
 *   MICAP    series C after Alley (IEEE MTT-18, 1970, as given by Bahl):
 *              C[pF] = (Er+1) L[um] ((N-3) A1 + A2),
 *              A1 = 4.409e-6 tanh(0.55 (H/W)^0.45),
 *              A2 = 9.92e-6  tanh(0.52 (H/W)^0.5)    [pF/um]
 *            in series with L = Z0 sqrt(ee) L / (3 c), and half the
 *            capacitance to ground of the whole finger area, a strip of
 *            width N W + (N-1) G and length L, at each pin
 * ------------------------------------------------------------------ */
static void ms_line(SBuf *b, const char *nm, const char *n1, const char *n2,
                    double w, double l, double h, double er)
{
    double z0, ee;
    microstrip_analyze(w, h, er, &z0, &ee);
    sb_add(b, "T%s %s 0 %s 0 Z0=%.8g TD=%.8g\n", nm, n1, n2, z0,
           l * sqrt(ee) / C0);
}

static void ms_bend(SBuf *b, const char *nm, const char *n1, const char *n2,
                    double w, int mit, double h, double er)
{
    double l, cap;
    if (mit) ms_mbend(w, h, er, &l, &cap);
    else ms_corner(w, h, er, &l, &cap);
    sb_add(b, "L%s_1 %s x%s_j %.8g\n", nm, n1, nm, l);
    sb_add(b, "L%s_2 x%s_j %s %.8g\n", nm, nm, n2, l);
    sb_add(b, "C%s x%s_j 0 %.8g\n", nm, nm, cap);
}

static void ms_warn(const Comp *c, const char *what)
{
    if (!netlist_warning[0])
        snprintf(netlist_warning, sizeof netlist_warning, "warning: %s: %s",
                 c->name, what);
}

static int ms_shapes(SBuf *b, const Comp *c, const char *sname)
{
    const char *nm = c->def->name;
    const char *p1 = pin_node(c, 0), *p2 = pin_node(c, 1);
    const char *base = c->name;     /* element names: T<name>_k, ...      */
    double h, er;                   /* internal nodes: <sname>_...        */

    if (strcmp(nm, "MCURVE") && strcmp(nm, "MEANDER") &&
        strcmp(nm, "MTAPER") && strcmp(nm, "MICAP"))
        return 0;
    msub_params(&h, &er);

    if (!strcmp(nm, "MCURVE")) {
        double w = dval(c, "W", 0.6e-3), r = dval(c, "Radius", 2e-3);
        double a = dval(c, "Angle", 90.0), l = r * fabs(a) * M_PI / 180.0;
        double z0, ee;
        if (w <= 0 || r <= 0 || a == 0) {
            sb_add(b, "* %s: bad geometry (W, Radius > 0, Angle not 0)\n",
                   c->name);
            sb_add(b, "R%s %s %s 1e-3\n", sname, p1, p2);
            ms_warn(c, "bad curve geometry");
            return 1;
        }
        microstrip_analyze(w, h, er, &z0, &ee);
        sb_add(b, "* %s: curve W=%g Radius=%g Angle=%g deg H=%g Er=%g -> "
               "length %.4g, Z0=%.4g Eeff=%.4g\n", c->name, w, r, a, h, er,
               l, z0, ee);
        if (r < 2 * w) ms_warn(c, "Radius < 2 W, the curve is modelled as a "
                               "straight line of the same length");
        ms_line(b, base, p1, p2, w, l, h, er);
        return 1;
    }

    if (!strcmp(nm, "MEANDER")) {
        double w = dval(c, "W", 0.6e-3), l = dval(c, "L", 5e-3);
        double gap = dval(c, "S", 1e-3), n = dval(c, "N", 5);
        const char *corner = comp_param(c, "Corner");
        int mit = !strncasecmp(corner, "mit", 3), k, nr = (int)lrint(n);
        char prev[NAMELEN + 24], a[NAMELEN + 24], bb[NAMELEN + 24];
        char nmk[NAMELEN + 24], nx[NAMELEN + 24];
        if (w <= 0 || l <= 0 || gap <= 0 || nr < 1 || nr > 200 ||
            fabs(n - nr) > 1e-9) {
            sb_add(b, "* %s: bad geometry (W, L, S > 0, N = 1..200 runs)\n",
                   c->name);
            sb_add(b, "R%s %s %s 1e-3\n", sname, p1, p2);
            ms_warn(c, "bad meander geometry");
            return 1;
        }
        sb_add(b, "* %s: meander W=%g L=%g S=%g N=%d %s corners H=%g Er=%g "
               "-> trace length %.4g, size %.4g x %.4g\n", c->name, w, l, gap,
               nr, mit ? "mitered" : "square", h, er,
               nr * l + (nr - 1) * (gap + 2 * w), l + 2 * w,
               nr * w + (nr - 1) * gap);
        if (gap < h && nr > 1)
            ms_warn(c, "S < H: the coupling between the meander runs, which "
                    "is neglected, is strong");
        strlcpy0(prev, p1, sizeof prev);
        for (k = 1; k <= nr; k++) {
            const char *end;
            if (k < nr) {
                snprintf(nx, sizeof nx, "%s_r%d", sname, k);
                end = nx;
            } else
                end = p2;
            snprintf(nmk, sizeof nmk, "%s_%d", base, k);
            ms_line(b, nmk, prev, end, w, l, h, er);
            if (k == nr) break;
            /* U turn: bend, connecting line (gap S), bend */
            snprintf(a, sizeof a, "%s_u%da", sname, k);
            snprintf(bb, sizeof bb, "%s_u%db", sname, k);
            snprintf(nmk, sizeof nmk, "%s_b%da", base, k);
            ms_bend(b, nmk, end, a, w, mit, h, er);
            snprintf(nmk, sizeof nmk, "%s_c%d", base, k);
            ms_line(b, nmk, a, bb, w, gap, h, er);
            snprintf(nmk, sizeof nmk, "%s_b%db", base, k);
            snprintf(prev, sizeof prev, "%s_s%d", sname, k + 1);
            ms_bend(b, nmk, bb, prev, w, mit, h, er);
        }
        return 1;
    }

    if (!strcmp(nm, "MTAPER")) {
        double w1 = dval(c, "W1", 1.2e-3), w2 = dval(c, "W2", 0.3e-3);
        double l = dval(c, "L", 10e-3), ns = dval(c, "Nseg", 20);
        const char *shape = comp_param(c, "Shape");
        int ex = !strncasecmp(shape, "exp", 3), k, n = (int)lrint(ns);
        double z1, z2, ee;
        char prev[NAMELEN + 24], nx[NAMELEN + 24], nmk[NAMELEN + 24];
        if (w1 <= 0 || w2 <= 0 || l <= 0 || n < 1 || n > 500) {
            sb_add(b, "* %s: bad geometry (W1, W2, L > 0, Nseg = 1..500)\n",
                   c->name);
            sb_add(b, "R%s %s %s 1e-3\n", sname, p1, p2);
            ms_warn(c, "bad taper geometry");
            return 1;
        }
        microstrip_analyze(w1, h, er, &z1, &ee);
        microstrip_analyze(w2, h, er, &z2, &ee);
        sb_add(b, "* %s: %s taper W1=%g W2=%g L=%g H=%g Er=%g, %d sections "
               "-> Z0 %.4g to %.4g\n", c->name, ex ? "exponential" : "linear",
               w1, w2, l, h, er, n, z1, z2);
        strlcpy0(prev, p1, sizeof prev);
        for (k = 0; k < n; k++) {
            double x = (k + 0.5) / n, w;
            const char *end;
            if (ex) w = microstrip_synth(z1 * pow(z2 / z1, x), h, er);
            else w = w1 + (w2 - w1) * x;
            if (k < n - 1) {
                snprintf(nx, sizeof nx, "%s_%d", sname, k + 1);
                end = nx;
            } else
                end = p2;
            snprintf(nmk, sizeof nmk, "%s_%d", base, k + 1);
            ms_line(b, nmk, prev, end, w, l / n, h, er);
            strlcpy0(prev, end, sizeof prev);
        }
        return 1;
    }

    /* MICAP */
    {
        double w = dval(c, "W", 0.1e-3), g = dval(c, "G", 0.1e-3);
        double l = dval(c, "L", 1e-3), n = dval(c, "N", 8);
        double a1, a2, cs, wt, z0, ee, ls, csh;
        int nf = (int)lrint(n);
        if (w <= 0 || g <= 0 || l <= 0 || nf < 2 || nf > 200 ||
            fabs(n - nf) > 1e-9) {
            sb_add(b, "* %s: bad geometry (W, G, L > 0, N = 2..200 fingers)\n",
                   c->name);
            sb_add(b, "C%s %s %s 1e-18\n", sname, p1, p2);
            ms_warn(c, "bad interdigital capacitor geometry");
            return 1;
        }
        a1 = 4.409e-6 * tanh(0.55 * pow(h / w, 0.45));
        a2 = 9.92e-6 * tanh(0.52 * pow(h / w, 0.5));
        cs = (er + 1) * (l * 1e6) * ((nf - 3) * a1 + a2) * 1e-12;
        wt = nf * w + (nf - 1) * g;
        microstrip_analyze(wt, h, er, &z0, &ee);
        ls = z0 * sqrt(ee) * l / (3 * C0);
        csh = l * sqrt(ee) / (C0 * z0);
        sb_add(b, "* %s: interdigital capacitor W=%g G=%g L=%g N=%d H=%g "
               "Er=%g\n*   -> C=%.4g L=%.4g C1=C2=%.4g (width %.4g: Z0=%.4g "
               "Eeff=%.4g)\n", c->name, w, g, l, nf, h, er, cs, ls, csh / 2,
               wt, z0, ee);
        if (g / w < 0.5 || g / w > 2)
            ms_warn(c, "the capacitance formula assumes a finger width W "
                    "close to the gap G");
        sb_add(b, "L%s %s %s_m %.8g\n", base, p1, sname, ls);
        sb_add(b, "C%s_s %s_m %s %.8g\n", base, sname, p2, cs);
        sb_add(b, "C%s_1 %s 0 %.8g\n", base, p1, csh / 2);
        sb_add(b, "C%s_2 %s 0 %.8g\n", base, p2, csh / 2);
        return 1;
    }
}

/* ------------------------------------------------------------------
 * packages: SMD chip (0402, 0603) on R, C, L and SOT23 / SOT323 on the
 * devices.  Each pin gets its pad (capacitance to the ground of the
 * MSUB, if there is one) and a series inductance to an internal node,
 * where the component itself is connected.  Chips also get a parallel
 * capacitance across the body, SOT packages a capacitance between
 * each pair of leads.
 * ------------------------------------------------------------------ */
typedef struct {
    const char *name;
    int         chip;           /* 1: 0402/0603, 0: SOT              */
    double      padw, padl;     /* pad width, length (m)             */
    double      ls[3], cp[3];   /* chip: per R, C, L; SOT: [0]       */
} PkgDef;

static const PkgDef pkgs[] = {
    { "0402",   1, 0.60e-3, 0.50e-3, { 0.40e-9, 0.40e-9, 0 },
                                     { 0.03e-12, 0, 0.10e-12 } },
    { "0603",   1, 0.90e-3, 0.80e-3, { 0.60e-9, 0.60e-9, 0 },
                                     { 0.05e-12, 0, 0.15e-12 } },
    { "SOT23",  0, 0.60e-3, 1.00e-3, { 1.0e-9 }, { 0.06e-12 } },
    { "SOT323", 0, 0.40e-3, 0.65e-3, { 0.6e-9 }, { 0.04e-12 } },
};

/* emits the package and sets pkg_comp; returns -1 on error */
static int pkg_begin(SBuf *b, const Comp *c, char *err, int errlen)
{
    const char *pk, *nm = c->def->name;
    char sname[NAMELEN + 4], v[VALLEN];
    const PkgDef *p = NULL;
    double ls, cp, cpad = 0, h, er;
    int i, k, n = c->def->npins, kind;

    pkg_comp = NULL;
    memset(pkg_node, 0, sizeof pkg_node);
    if (param_index(c->def, "Pkg") < 0) return 0;
    pk = comp_param(c, "Pkg");
    while (isspace((unsigned char)*pk)) pk++;
    if (!*pk || !strcasecmp(pk, "none")) return 0;
    if (!strncasecmp(pk, "SMD", 3)) pk += 3;     /* SMD0402 = 0402 */
    for (i = 0; i < (int)(sizeof pkgs / sizeof pkgs[0]); i++)
        if (!strcasecmp(pk, pkgs[i].name)) p = &pkgs[i];
    kind = !strcmp(nm, "R") ? 0 : !strcmp(nm, "C") ? 1 : !strcmp(nm, "L") ? 2 : -1;
    if (!p || (kind >= 0) != p->chip) {
        if (!err[0]) snprintf(err, errlen, "%s: unknown package %s (use %s)",
                              c->name, pk, kind >= 0 ? "0402 (SMD0402) or 0603" :
                              "SOT23 or SOT323");
        return -1;
    }
    netlist_spice_name(c, sname, sizeof sname);
    ls = p->ls[p->chip ? kind : 0];
    cp = p->cp[p->chip ? kind : 0];
    strlcpy0(v, comp_param(c, "Lpkg"), sizeof v);
    if (*v) parse_value(v, &ls);
    strlcpy0(v, comp_param(c, "Cpkg"), sizeof v);
    if (*v) parse_value(v, &cp);
    if (have_msub()) {
        msub_params(&h, &er);
        cpad = pad_cap(p->padw, p->padl, h, er);
    }
    sb_add(b, "* %s: package %s: %s=%.4g %s=%.4g, pads %gx%g mm ",
           c->name, p->name, p->chip ? "series L" : "lead L", ls,
           p->chip ? "parallel C" : "lead-to-lead C", cp, p->padw * 1e3,
           p->padl * 1e3);
    if (have_msub()) sb_add(b, "C=%.4g\n", cpad);
    else sb_add(b, "(no MSUB: pads ignored)\n");
    for (k = 0; k < n && k < MAXPINS; k++) {
        const char *ext = pin_node(c, k);
        if (cpad > 0 && !is_gnd_name(ext))     /* a grounded pad is shorted */
            sb_add(b, "C%s_pad%d %s 0 %.8g\n", sname, k + 1, ext, cpad);
        if (ls > 0) {
            snprintf(pkg_node[k], sizeof pkg_node[k], "%s_pk%d", sname, k + 1);
            sb_add(b, "L%s_pk%d %s %s %.8g\n", sname, k + 1, ext, pkg_node[k],
                   p->chip ? ls / 2 : ls);
        }
    }
    if (cp > 0) {
        if (p->chip) {      /* across the body, inside the series L */
            sb_add(b, "C%s_pk %s %s %.8g\n", sname,
                   pkg_node[0][0] ? pkg_node[0] : pin_node(c, 0),
                   pkg_node[1][0] ? pkg_node[1] : pin_node(c, 1), cp);
        } else
            for (i = 0; i < n; i++)
                for (k = i + 1; k < n; k++)
                    sb_add(b, "C%s_pk%d%d %s %s %.8g\n", sname, i + 1, k + 1,
                           pin_node(c, i), pin_node(c, k), cp);
    }
    pkg_comp = c;           /* from here on the pins are the inner nodes */
    return 1;
}

/* ------------------------------------------------------------------
 * Touchstone file as a circuit element (S1P, S2P).
 * Each port j (pin node p_j, reference node 0) is a resistor z0 from
 * p_j to an internal node m_j and a controlled source
 *     V(m_j) = sum_k S_jk(f) * x_k ,   x_k = 2 V(p_k) - V(m_k)
 * x_k is 2*sqrt(z0) times the incident wave a_k, V(m_j) the same for the
 * reflected wave b_j, so b = S a holds at every frequency.  The real
 * part of S_jk multiplies x_k directly; the imaginary part multiplies
 * y_k = j (f/1GHz) x_k (current x_k into a 1/(2pi 1G) H inductor) with
 * the gain Im(S_jk) * 1G/f.  Both gains are pwl() tables of the ngspice
 * variable hertz, which ngspice evaluates at each AC / SP frequency.
 * At hertz = 0 (OP, DC, TRAN) only the real part at the lowest data
 * frequency remains.
 * ------------------------------------------------------------------ */
#define SNP_FREF 1e9

static double snp_fmin, snp_fmax;   /* common data range, for warnings */
static int    snp_count;

static void pwl_point(SBuf *b, int *col, double f, double v)
{
    if (*col >= 4) { sb_add(b, "\n+ "); *col = 0; }
    sb_add(b, ",%.10g,%.10g", f, v);
    (*col)++;
}

static void snp_table(SBuf *b, const Dataset *ds, int var, int imag)
{
    const double *fr = ds->re[0];
    const double *v = imag ? ds->im[var] : ds->re[var];
    double last = -1, f0 = -1, fl = 0, vl = 0;
    int p, k, col = 0;

    sb_add(b, "pwl(hertz");
    for (p = 0; p < ds->npts; p++) {
        double f = fr[p], g;
        if (f <= last || (imag && f <= 0)) continue;
        g = imag ? v[p] * SNP_FREF / f : v[p];
        if (f0 < 0) {
            f0 = f;
            /* below the data: real part held, imaginary part -> 0 with f */
            if (imag) { pwl_point(b, &col, 0, 0); pwl_point(b, &col, f * 1e-6, g); }
            else if (f > 0) pwl_point(b, &col, 0, g);
        }
        pwl_point(b, &col, f, g);
        last = f; fl = f; vl = v[p];
    }
    if (f0 < 0) { sb_add(b, ",0,0,1,0)"); return; }
    /* above the data: S held (Im gain falls as 1/f) */
    if (imag)
        for (k = 1; k <= 12; k++) {
            double f = fl * (double)(1 << k);
            pwl_point(b, &col, f, vl * SNP_FREF / f);
        }
    pwl_point(b, &col, 1e15, imag ? vl * SNP_FREF / 1e15 : vl);
    sb_add(b, ")");
}

/* ------------------------------------------------------------------
 * Touchstone block as a rational model (Model = fit, or auto with a TRAN
 * controller on the page).  The vector fit of vfit.c gives, for every
 * input k, common poles and S_jk(s) = d_jk + sum c_jkn phi_n(s).  With
 * the incident-wave voltage x_k = 2 v(p_k) - v(m_k) (node u_k), each
 * pole is a state node driven by x_k; scaled by a = |p| so that every
 * element value is of order one:
 *   real p:      (1/a) x' = -x + u         (C = 1/a, R = 1, G = 1)
 *                term (c/a) x
 *   pair s+jw:   (1/a) x1' = (s/a) x1 - (w/a) x2 + u
 *                (1/a) x2' = (w/a) x1 + (s/a) x2
 *                term (2/a)(c1 x1 - c2 x2)
 * and the reflected-wave source is v(m_j) = sum_k d_jk u_k + terms.
 * Being made of R, C and linear controlled sources, the model is valid
 * in every analysis.  The fits are kept for the session (file, size,
 * modification time and order).
 * ------------------------------------------------------------------ */
static int nl_has_tran;

typedef struct {
    char   path[PATH_MAX];
    long   size, mtime;
    int    order;
    VFModel m;
} VFCache;
static VFCache *vfcache;
static int nvfcache;

static const VFModel *vf_cached(const char *path, const Dataset *ds,
                                int order, char *err, int errlen)
{
    struct stat st;
    int i;
    VFCache *e;
    if (stat(path, &st) != 0) memset(&st, 0, sizeof st);
    for (i = 0; i < nvfcache; i++) {
        e = &vfcache[i];
        if (!strcmp(e->path, path) && e->size == (long)st.st_size &&
            e->mtime == (long)st.st_mtime && e->order == order)
            return &e->m;
    }
    vfcache = realloc(vfcache, (nvfcache + 1) * sizeof *vfcache);
    e = &vfcache[nvfcache];
    if (!vf_fit(ds, order, &e->m, err, errlen)) return NULL;
    strlcpy0(e->path, path, sizeof e->path);
    e->size = (long)st.st_size;
    e->mtime = (long)st.st_mtime;
    e->order = order;
    nvfcache++;
    return &e->m;
}

static void snp_fit_model(SBuf *b, const Comp *c, const VFModel *m,
                          const char *sname, double z0)
{
    int n = m->nports, j, k, t, col;
    int nreal = 0;
    for (t = 0; t < m->n; t++) if (m->kind[t] == 0) nreal++;
    sb_add(b, "*   rational fit: %d poles (%d real, %d pairs), error rms %.3g "
           "max %.3g\n", m->n, nreal, (m->n - nreal) / 2, m->rms, m->maxerr);
    if (m->passive)
        sb_add(b, "*   passive data (max singular value %.4f): model %.4f "
               "after %d correction(s)%s\n", m->sig_data, m->sig_fit,
               m->enforce_iter, m->scaled < 1 ? ", scaled" : "");
    else
        sb_add(b, "*   active data (max singular value %.4f): stable poles, "
               "passivity not enforced\n", m->sig_data);
    for (k = 0; k < n; k++) {
        sb_add(b, "B%s_u%d %s_u%d 0 V = 2*v(%s)-v(%s_m%d)\n", sname, k + 1,
               sname, k + 1, pin_node(c, k), sname, k + 1);
        for (t = 0; t < m->n; t++) {
            double a = hypot(m->pr[t], m->pi[t]);
            if (m->kind[t] == 0) {
                sb_add(b, "C%s_%dx%d %s_%dx%d 0 %.10g\n", sname, k + 1, t,
                       sname, k + 1, t, 1.0 / a);
                sb_add(b, "R%s_%dx%d %s_%dx%d 0 1\n", sname, k + 1, t,
                       sname, k + 1, t);
                sb_add(b, "G%s_%dx%d 0 %s_%dx%d %s_u%d 0 1\n", sname, k + 1,
                       t, sname, k + 1, t, sname, k + 1);
            } else if (m->kind[t] == 1) {
                double s = -m->pr[t], w = m->pi[t];
                int h;
                for (h = 0; h < 2; h++) {
                    char x = h ? 'b' : 'a';
                    sb_add(b, "C%s_%dx%d%c %s_%dx%d%c 0 %.10g\n", sname, k + 1,
                           t, x, sname, k + 1, t, x, 1.0 / a);
                    sb_add(b, "R%s_%dx%d%c %s_%dx%d%c 0 %.10g\n", sname, k + 1,
                           t, x, sname, k + 1, t, x, a / s);
                }
                sb_add(b, "G%s_%dx%di 0 %s_%dx%da %s_u%d 0 1\n", sname, k + 1,
                       t, sname, k + 1, t, sname, k + 1);
                sb_add(b, "G%s_%dx%da 0 %s_%dx%da %s_%dx%db 0 %.10g\n", sname,
                       k + 1, t, sname, k + 1, t, sname, k + 1, t, -w / a);
                sb_add(b, "G%s_%dx%db 0 %s_%dx%db %s_%dx%da 0 %.10g\n", sname,
                       k + 1, t, sname, k + 1, t, sname, k + 1, t, w / a);
            }
        }
    }
    for (j = 0; j < n; j++) {
        sb_add(b, "R%s_z%d %s %s_m%d %.10g\n", sname, j + 1, pin_node(c, j),
               sname, j + 1, z0);
        sb_add(b, "B%s_b%d %s_m%d 0 V = 0", sname, j + 1, sname, j + 1);
        col = 0;
        for (k = 0; k < n; k++) {
            int e = j * n + k;
            sb_add(b, "\n+ %+.10g*v(%s_u%d)", m->d[e], sname, k + 1);
            for (t = 0; t < m->n; t++) {
                double a = hypot(m->pr[t], m->pi[t]);
                if (col++ % 3 == 0) sb_add(b, "\n+");
                if (m->kind[t] == 0)
                    sb_add(b, " %+.10g*v(%s_%dx%d)", m->c[e][t] / a, sname,
                           k + 1, t);
                else if (m->kind[t] == 1)
                    sb_add(b, " %+.10g*v(%s_%dx%da) %+.10g*v(%s_%dx%db)",
                           2 * m->c[e][t] / a, sname, k + 1, t,
                           -2 * m->c[e][t + 1] / a, sname, k + 1, t);
            }
        }
        sb_add(b, "\n");
    }
}

/* the S1P / S2P blocks, and every part whose model is a Touchstone file
   (parameter Type = s2p). The block is single ended against node 0, so a
   three pin device gives its base / gate to port 1 and its collector /
   drain to port 2, and its emitter / source has to be grounded. */
static int snp_element(SBuf *b, const Comp *c, char *err, int errlen)
{
    const char *nm = c->def->name, *fn = comp_param(c, "File");
    char path[2100], e2[256], sname[NAMELEN + 4];
    Dataset *ds;
    int n = c->def->npins, j, k, port[MAXPINS], common = -1;
    int native = !strcmp(nm, "S1P") || !strcmp(nm, "S2P");

    if (!native && strcmp(comp_model_type(c), "s2p")) return 0;
    if (n > 2) {                     /* a device: two ports, one ground */
        int p1 = -1, p2 = -1;
        for (k = 0; k < n; k++) {
            const char *pn = c->def->pinname[k];
            if (!pn || !*pn) continue;
            if (!strcmp(pn, "B") || !strcmp(pn, "G")) p1 = k;
            else if (!strcmp(pn, "C") || !strcmp(pn, "D")) p2 = k;
            else common = k;
        }
        if (n != 3 || p1 < 0 || p2 < 0 || common < 0) {
            if (!err[0]) snprintf(err, errlen, "%s: the S2P model needs "
                                  "base/gate, collector/drain and a "
                                  "grounded emitter/source", c->name);
            return 1;
        }
        port[0] = p1;
        port[1] = p2;
        n = 2;
    } else
        for (k = 0; k < n; k++) port[k] = k;
    if (common >= 0 && strcmp(pin_node(c, common), "0")) {
        if (!err[0]) snprintf(err, errlen, "%s: with the S2P model the %s "
                              "must be connected to ground (it is on %s)",
                              c->name, c->def->pinname[common],
                              pin_node(c, common));
        return 1;
    }
    if (!*fn) {
        if (!err[0]) snprintf(err, errlen, "%s: no Touchstone file given "
                              "(parameter File)", c->name);
        return 1;
    }
    if (!datafile_resolve(fn, path, sizeof path)) {
        if (!err[0]) snprintf(err, errlen, "%s: cannot find %s", c->name, fn);
        return 1;
    }
    ds = touchstone_read(path, e2, sizeof e2);
    if (!ds) {
        if (!err[0]) snprintf(err, errlen, "%s: %s: %s", c->name, fn, e2);
        return 1;
    }
    if (ds->nports != n || ds->npts < 1) {
        if (!err[0]) snprintf(err, errlen, "%s: %s has %d port(s), %s needs %d",
                              c->name, fn, ds->nports,
                              native ? nm : "an S2P model", n);
        dataset_free(ds);
        return 1;
    }
    netlist_spice_name(c, sname, sizeof sname);
    sb_add(b, "* %s: %s, %d port(s), %d points, %g..%g Hz, z0=%g\n", c->name,
           fn, n, ds->npts, ds->re[0][0], ds->re[0][ds->npts - 1], ds->z0);
    {
        /* only the S1P / S2P blocks choose the model; for the other
           parts it is automatic (fit with a transient analysis) */
        const char *mode = native ? comp_param(c, "Model") : "auto";
        const char *os = native ? comp_param(c, "Order") : "";
        double ov = 0;
        int fit;
        while (isspace((unsigned char)*mode)) mode++;
        while (isspace((unsigned char)*os)) os++;
        if (!*mode || !strncasecmp(mode, "auto", 4)) fit = nl_has_tran;
        else if (!strncasecmp(mode, "fit", 3)) fit = 1;
        else if (!strncasecmp(mode, "table", 5)) fit = 0;
        else {
            if (!err[0]) snprintf(err, errlen, "%s: Model must be auto, table "
                                  "or fit", c->name);
            dataset_free(ds);
            return 1;
        }
        if (*os && (!parse_value(os, &ov) || ov < 1 || ov > VF_MAXN - 1 ||
                    ov != floor(ov))) {
            if (!err[0]) snprintf(err, errlen, "%s: Order must be a whole "
                                  "number from 1 to %d, or blank", c->name,
                                  VF_MAXN - 1);
            dataset_free(ds);
            return 1;
        }
        if (fit) {
            char e3[256];
            const VFModel *m;
            e3[0] = 0;
            m = vf_cached(path, ds, (int)ov, e3, sizeof e3);
            if (!m) {
                if (!err[0]) snprintf(err, errlen, "%s: %s: %s", c->name, fn, e3);
                dataset_free(ds);
                return 1;
            }
            snp_fit_model(b, c, m, sname, ds->z0);
            if (ds->re[0][0] > 0.02 * ds->re[0][ds->npts - 1]) {
                sb_add(b, "*   the data start at %g Hz: below, down to DC, the "
                       "model is extrapolated\n", ds->re[0][0]);
                if (!netlist_warning[0])
                    snprintf(netlist_warning, sizeof netlist_warning,
                             "warning: %s: %s starts at %g Hz; the model is "
                             "extrapolated below, so slow transients and the "
                             "DC point are estimates", c->name, fn,
                             ds->re[0][0]);
            }
            if (m->rms > 0.01 * m->smax && !netlist_warning[0])
                snprintf(netlist_warning, sizeof netlist_warning,
                         "warning: %s: the rational fit of %s is poor (rms "
                         "error %.3g); set Order or check the data", c->name,
                         fn, m->rms);
            dataset_free(ds);
            return 1;
        }
    }
    if (!snp_count++) { snp_fmin = ds->re[0][0]; snp_fmax = ds->re[0][ds->npts - 1]; }
    else {
        if (ds->re[0][0] > snp_fmin) snp_fmin = ds->re[0][0];
        if (ds->re[0][ds->npts - 1] < snp_fmax) snp_fmax = ds->re[0][ds->npts - 1];
    }
    for (k = 0; k < n; k++) {
        sb_add(b, "B%s_g%d 0 %s_y%d I = 2*v(%s)-v(%s_m%d)\n", sname, k + 1,
               sname, k + 1, pin_node(c, port[k]), sname, k + 1);
        sb_add(b, "L%s_y%d %s_y%d 0 %.12g\n", sname, k + 1, sname, k + 1,
               1.0 / (2.0 * M_PI * SNP_FREF));
    }
    for (j = 0; j < n; j++) {
        sb_add(b, "R%s_z%d %s %s_m%d %.10g\n", sname, j + 1,
               pin_node(c, port[j]), sname, j + 1, ds->z0);
        sb_add(b, "B%s_b%d %s_m%d 0 V = 0", sname, j + 1, sname, j + 1);
        for (k = 0; k < n; k++) {
            int var = 1 + j * n + k;
            sb_add(b, "\n+ + ");
            snp_table(b, ds, var, 0);
            sb_add(b, "*(2*v(%s)-v(%s_m%d))", pin_node(c, port[k]), sname,
                   k + 1);
            sb_add(b, "\n+ + ");
            snp_table(b, ds, var, 1);
            sb_add(b, "*v(%s_y%d)", sname, k + 1);
        }
        sb_add(b, "\n");
    }
    dataset_free(ds);
    return 1;
}

/* ------------------------------------------------------------------
 * device with an external SPICE model file (parameters File / Model)
 * ------------------------------------------------------------------ */
#define MAXINCL 32
static char included[MAXINCL][PATH_MAX + 80];
static int  nincluded;
static char used_name[MAXINCL * 4][64];          /* chosen definitions */
static char used_key[MAXINCL * 4][PATH_MAX + 80];
static int  nused;
static int  incl_floor, used_floor;     /* first entry of this level */

static void include_once(SBuf *b, const char *path, const char *section)
{
    char key[PATH_MAX + 80];
    int i;
    snprintf(key, sizeof key, "%s|%s", path, section);
    for (i = incl_floor; i < nincluded; i++)
        if (!strcmp(included[i], key)) return;
    if (nincluded < MAXINCL) strlcpy0(included[nincluded++], key, sizeof key);
    if (*section) sb_add(b, ".lib \"%s\" %s\n", path, section);
    else sb_add(b, ".include \"%s\"\n", path);
}

/* returns 0 if the device has no File (use the built-in model) */
static int ext_device(SBuf *b, const Comp *c, char *err, int errlen)
{
    const char *fn = comp_param(c, "File"), *mn = comp_param(c, "Model");
    const char *sc = comp_param(c, "Section");
    char path[2100], full[PATH_MAX], e2[300], sname[NAMELEN + 4];
    char sec[80], pick[140], note[110];
    SpiceEntry ent[256];
    const SpiceEntry *e;
    int n, k, i, j;

    if (!c->def->modtype || param_index(c->def, "File") < 0) return 0;
    while (isspace((unsigned char)*fn)) fn++;
    if (!*fn) return 0;
    /* Section: the .lib section of File to pull in; blank = the section
       the model itself was found in (the behaviour before 2.3d) */
    while (isspace((unsigned char)*sc)) sc++;
    strlcpy0(sec, sc, sizeof sec);
    for (j = (int)strlen(sec); j > 0 && isspace((unsigned char)sec[j - 1]); j--)
        sec[j - 1] = 0;
    if (!datafile_resolve(fn, path, sizeof path)) {
        if (!err[0]) snprintf(err, errlen, "%s: cannot find model file %s",
                              c->name, fn);
        return 1;
    }
    if (!realpath(path, full)) strlcpy0(full, path, sizeof full);
    n = spicelib_scan(full, ent, 256, e2, sizeof e2);
    if (n < 0) {
        if (!err[0]) snprintf(err, errlen, "%s: %s", c->name, e2);
        return 1;
    }
    /* a model of the wanted section wins; NAME@SECTION in Model still
       says which section the model must come from */
    if (sec[0] && mn[0] && !strchr(mn, '@')) {
        snprintf(pick, sizeof pick, "%s@%s", mn, sec);
        k = spicelib_pick(c->def, ent, n, pick, e2, sizeof e2);
        if (k < 0) k = spicelib_pick(c->def, ent, n, mn, e2, sizeof e2);
    } else
        k = spicelib_pick(c->def, ent, n, mn, e2, sizeof e2);
    if (k < 0) {
        if (!err[0]) snprintf(err, errlen, "%s: %s: %s", c->name, fn, e2);
        return 1;
    }
    e = &ent[k];
    if (!sec[0]) strlcpy0(sec, e->section, sizeof sec);
    if (sec[0]) snprintf(note, sizeof note, ", .lib section %s", sec);
    else note[0] = 0;
    /* one netlist cannot hold two definitions with the same name, e.g.
       the same model from two corners of a .lib file */
    {
        char key[PATH_MAX + 80];
        snprintf(key, sizeof key, "%s|%s", full, sec);
        for (i = used_floor; i < nused; i++)
            if (!strcasecmp(used_name[i], e->name) && strcmp(used_key[i], key)) {
                if (!err[0]) snprintf(err, errlen, "%s: %s is already used from "
                                      "another file or .lib section; one "
                                      "simulation can use only one of them",
                                      c->name, e->name);
                return 1;
            }
        if (nused < MAXINCL * 4) {
            strlcpy0(used_name[nused], e->name, sizeof used_name[0]);
            strlcpy0(used_key[nused], key, sizeof used_key[0]);
            nused++;
        }
    }
    include_once(b, full, sec);
    netlist_spice_name(c, sname, sizeof sname);
    if (strcmp(e->type, "subckt")) {        /* .model: built-in element */
        sb_add(b, "* %s: model %s (%s) from %s%s\n", c->name, e->name,
               e->type, fn, note);
        model_override = e->name;
        expand_template(b, c);
        model_override = NULL;
        return 1;
    }
    /* .subckt: pins in the order of the symbol (A K / C B E / D G S);
       a 4th MOS node is the bulk, tied to the source */
    sb_add(b, "* %s: subcircuit %s (%d nodes) from %s%s\n", c->name, e->name,
           e->nnodes, fn, note);
    sb_add(b, "X%s", sname);
    for (i = 0; i < e->nnodes; i++) {
        if (i < c->def->npins) sb_add(b, " %s", pin_node(c, i));
        else if (i == 3 && strstr(c->def->modtype, "MOS") && c->def->npins == 3)
            sb_add(b, " %s", pin_node(c, 2));
        else sb_add(b, " 0");
    }
    sb_add(b, " %s", e->name);
    /* pass the instance parameters the subcircuit declares */
    for (i = 0; i < c->def->nparams; i++) {
        const ParamDef *p = &c->def->params[i];
        char list[256], v[VALLEN + 16], *tok, *save = NULL;
        if (p->model || !c->val[i][0] || !strcasecmp(p->name, "File") ||
            !strcasecmp(p->name, "Model") || !strcasecmp(p->name, "Type") ||
            !strcasecmp(p->name, "Section"))
            continue;
        strlcpy0(list, e->params, sizeof list);
        for (tok = strtok_r(list, " ", &save); tok; tok = strtok_r(NULL, " ", &save))
            if (!strcasecmp(tok, p->name)) {
                numval(c->val[i], v, sizeof v);
                sb_add(b, " %s=%s", p->name, v);
                break;
            }
    }
    sb_add(b, "\n");
    return 1;
}

/* a value for use inside an ngspice expression: number or (variable) */
static void expr_val(const Comp *c, const char *p, char *out, int outlen)
{
    char v[VALLEN + 16];
    size_t n;
    numval(comp_param(c, p), v, sizeof v);
    n = strlen(v);
    if (n >= 2 && v[0] == '{' && v[n - 1] == '}') {
        v[n - 1] = 0;
        snprintf(out, outlen, "(%s)", v + 1);
    } else
        snprintf(out, outlen, "%s", v);
}

/* coupled inductors (LCOUP) and ideal transformer (XFMR).  A 1 GOhm
   resistor between the two minus pins gives the secondary a DC path, so
   that a floating winding does not make the matrix singular. */
static int coupled_part(SBuf *b, const Comp *c, char *err, int errlen)
{
    const char *nm = c->def->name;
    char sname[NAMELEN + 4], v1[VALLEN + 32], v2[VALLEN + 32], k[VALLEN + 32];
    const char *p1, *p2, *s1, *s2;
    double d;

    if (strcmp(nm, "LCOUP") && strcmp(nm, "XFMR")) return 0;
    netlist_spice_name(c, sname, sizeof sname);
    p1 = pin_node(c, 0); p2 = pin_node(c, 1);
    s1 = pin_node(c, 2); s2 = pin_node(c, 3);
    if (!strcmp(nm, "LCOUP")) {
        if (parse_value(comp_param(c, "K"), &d) && fabs(d) > 1.0) {
            if (!err[0]) snprintf(err, errlen, "%s: coupling factor K must be "
                                  "between -1 and 1", c->name);
            return 1;
        }
        numval(comp_param(c, "L1"), v1, sizeof v1);
        numval(comp_param(c, "L2"), v2, sizeof v2);
        numval(comp_param(c, "K"), k, sizeof k);
        sb_add(b, "* %s: coupled inductors L1=%s L2=%s K=%s\n", c->name, v1, v2, k);
        sb_add(b, "L%s_1 %s %s %s\n", sname, p1, p2, v1);
        sb_add(b, "L%s_2 %s %s %s\n", sname, s1, s2, v2);
        sb_add(b, "K%s L%s_1 L%s_2 %s\n", sname, sname, sname, k);
    } else {
        if (parse_value(comp_param(c, "Ratio"), &d) && d == 0.0) {
            if (!err[0]) snprintf(err, errlen, "%s: Ratio must not be 0", c->name);
            return 1;
        }
        numval(comp_param(c, "Ratio"), v1, sizeof v1);
        /* V(1+,1-) = r V(2+,2-), I(2+) = -r I(1+) (currents into the pins) */
        sb_add(b, "* %s: ideal transformer, ratio N1/N2=%s\n", c->name, v1);
        sb_add(b, "E%s %s %s_x %s %s %s\n", sname, p1, sname, s1, s2, v1);
        sb_add(b, "V%s %s_x %s 0\n", sname, sname, p2);
        sb_add(b, "F%s %s %s V%s %s\n", sname, s2, s1, sname, v1);
    }
    if (strcmp(p2, s2))
        sb_add(b, "R%s_iso %s %s 1e9\n", sname, s2, p2);
    return 1;
}

/* C or L with a finite quality factor; returns 0 if ideal */
static int lossy_lc(SBuf *b, const Comp *c)
{
    const char *q = comp_param(c, "Q"), *mode = comp_param(c, "Mode");
    int isl = !strcmp(c->def->name, "L");
    char sname[NAMELEN + 4], qv[VALLEN + 32], fv[VALLEN + 32];
    char xv[VALLEN + 32], g[3 * VALLEN + 160];
    double d;
    int m;          /* 0 prop, 1 sqrt, 2 const */

    while (isspace((unsigned char)*q)) q++;
    if (!*q) return 0;
    if (parse_value(q, &d) && d <= 0) return 0;
    netlist_spice_name(c, sname, sizeof sname);
    expr_val(c, "Q", qv, sizeof qv);
    expr_val(c, "F", fv, sizeof fv);
    expr_val(c, isl ? "L" : "C", xv, sizeof xv);
    m = (mode[0] == 's' || mode[0] == 'S') ? 1 :
        (mode[0] == 'c' || mode[0] == 'C') ? 2 : 0;
    /* loss term w*X/Q(f) with Q(f) = Q*(f/F), Q*sqrt(f/F) or Q */
    if (m == 0) snprintf(g, sizeof g, "6.283185307179586*%s*%s/%s", fv, xv, qv);
    else if (m == 1)
        snprintf(g, sizeof g, "6.283185307179586*%s*sqrt(hertz*%s)/%s", xv, fv, qv);
    else snprintf(g, sizeof g, "6.283185307179586*%s*hertz/%s", xv, qv);
    sb_add(b, "* %s: Q=%s at F=%s, Q(f) %s\n", c->name, comp_param(c, "Q"),
           comp_param(c, "F"), m == 0 ? "proportional to f" :
           m == 1 ? "proportional to sqrt(f)" : "constant");
    if (isl) {      /* series resistance R = w*L/Q(f) */
        sb_add(b, "%s %s %s_q %s\n", sname, pin_node(c, 0), sname, xv);
        sb_add(b, "R%s_q %s_q %s r='%s%s'\n", sname, sname,
               pin_node(c, 1), m ? "1e-6+" : "", g);
    } else {        /* parallel conductance G = w*C/Q(f) */
        sb_add(b, "%s %s %s %s\n", sname, pin_node(c, 0), pin_node(c, 1),
               xv);
        sb_add(b, "R%s_q %s %s r='1/(%s%s)'\n", sname, pin_node(c, 0),
               pin_node(c, 1), m ? "1e-12+" : "", g);
    }
    return 1;
}

static void sim_line(SBuf *b, const Comp *c, const char *rawdir)
{
    const char *nm = c->def->name;
    char a[64], s1[64], s2[64], s3[64];
    if (!strcmp(nm, "OP")) {
        sb_add(b, "op\n");
    } else if (!strcmp(nm, "DCSWEEP")) {
        const char *src = comp_param(c, "Source");
        Comp *sc = comp_find(src);
        char sn[NAMELEN + 4];
        if (sc) netlist_spice_name(sc, sn, sizeof sn);
        else strlcpy0(sn, src, sizeof sn);
        numval(comp_param(c, "Start"), s1, sizeof s1);
        numval(comp_param(c, "Stop"), s2, sizeof s2);
        numval(comp_param(c, "Step"), s3, sizeof s3);
        sb_add(b, "dc %s %s %s %s\n", sn, s1, s2, s3);
    } else if (!strcmp(nm, "AC") || !strcmp(nm, "SP")) {
        const char *sw = comp_param(c, "Sweep");
        numval(comp_param(c, "Points"), a, sizeof a);
        numval(comp_param(c, "Start"), s1, sizeof s1);
        numval(comp_param(c, "Stop"), s2, sizeof s2);
        if (strcasecmp(sw, "lin") && strcasecmp(sw, "oct")) sw = "dec";
        sb_add(b, "%s %s %d %s %s\n", !strcmp(nm, "AC") ? "ac" : "sp", sw,
               (int)atof(a), s1, s2);
    } else if (!strcmp(nm, "TRAN")) {
        const char *ms = comp_param(c, "MaxStep");
        numval(comp_param(c, "Step"), s1, sizeof s1);
        numval(comp_param(c, "Stop"), s2, sizeof s2);
        numval(comp_param(c, "Start"), s3, sizeof s3);
        if (*ms) {
            numval(ms, a, sizeof a);
            sb_add(b, "tran %s %s %s %s\n", s1, s2, s3, a);
        } else
            sb_add(b, "tran %s %s %s\n", s1, s2, s3);
    } else
        return;
    sb_add(b, "write %s/%s.raw\n", rawdir ? rawdir : ".", c->name);
}

/* ------------------------------------------------------------------
 * hierarchy: every SUB instance refers to a .subckt made from its
 * sub-design file and the values of the sub-design variables (its VAR
 * entries, overridden by the instance Params).  Instances with the same
 * file and values share a .subckt.  The sub-circuits are generated
 * before the connectivity of the design that uses them, so that the
 * static connectivity tables can be reused level by level.
 * ------------------------------------------------------------------ */
#define MAXSUBDEF   64
#define MAXSUBDEPTH 16
typedef struct { const Comp *c; char sub[NAMELEN + 8]; } SubInst;
static SubInst *cur_inst;
static int      ncur_inst;
static char     subdef_key[MAXSUBDEF][PATH_MAX + 64 * MAXOVR];
static char     subdef_name[MAXSUBDEF][NAMELEN + 8];
static int      nsubdef;
static char     sub_stack[MAXSUBDEPTH][PATH_MAX];
static int      nsub_stack;
static SBuf     subs;                   /* the .subckt definitions */

static void emit_elements(SBuf *b, char *err, int errlen, int top,
                          int *nport, int *maxport, int *portseen);
static int  hier_prepare(char *err, int errlen);

#define MAXSCOPE_SAVE 64
typedef struct {
    int    n;
    char   name[MAXSCOPE_SAVE][NAMELEN];
    double v[MAXSCOPE_SAVE];
} ScopeSave;

static void scope_save(ScopeSave *s)
{
    int i;
    s->n = hier_scope_count();
    if (s->n > MAXSCOPE_SAVE) s->n = MAXSCOPE_SAVE;
    for (i = 0; i < s->n; i++) {
        const char *nm;
        hier_scope_item(i, &nm, &s->v[i]);
        strlcpy0(s->name[i], nm, NAMELEN);
    }
}

static void scope_restore(const ScopeSave *s)
{
    int i;
    hier_scope_clear();
    for (i = 0; i < s->n; i++) hier_scope_set(s->name[i], s->v[i]);
}

/* "W=1.2mm, L=2*x" -> values in the current scope */
static int parse_overrides(const Comp *c, PVarList *o, char *err, int errlen)
{
    char buf[VALLEN + 1], *tok, *save = NULL;
    o->n = 0;
    {   /* "k = 2" -> "k=2" */
        const char *src = comp_param(c, "Params");
        int j = 0;
        for (; *src && j < VALLEN; src++) {
            if (isspace((unsigned char)*src)) {
                const char *q = src;
                while (isspace((unsigned char)*q)) q++;
                if (*q == '=' || (j > 0 && buf[j - 1] == '=')) continue;
            }
            buf[j++] = *src;
        }
        buf[j] = 0;
    }
    for (tok = strtok_r(buf, " \t,;", &save); tok;
         tok = strtok_r(NULL, " \t,;", &save)) {
        char name[NAMELEN], val[VALLEN];
        double v;
        if (!hier_split_assign(tok, name, sizeof name, val, sizeof val)) {
            if (!err[0]) snprintf(err, errlen, "%s: Params: \"%s\" is not "
                                  "name=value (no spaces in a value)",
                                  c->name, tok);
            return 0;
        }
        if (!hier_eval(val, &v)) {
            if (!err[0]) snprintf(err, errlen, "%s: Params: cannot evaluate "
                                  "%s=%s", c->name, name, val);
            return 0;
        }
        if (o->n < MAXOVR) {
            strlcpy0(o->name[o->n], name, NAMELEN);
            o->v[o->n++] = v;
        }
    }
    return 1;
}

/* the .subckt of a sub-design with the given overrides; returns its
   name, or NULL with err set */
static const char *sub_define(const Comp *inst, const char *path,
                              const PVarList *ovr, char *err, int errlen)
{
    char key[sizeof subdef_key[0]], stem[NAMELEN], bad[NAMELEN] = "";
    char nodes[MAXPINS][NAMELEN];
    Design *parent = D, *ch;
    SubInst *save_inst = cur_inst;
    int save_ninst = ncur_inst, save_incl = incl_floor, save_used = used_floor;
    int save_nincl = nincluded, save_nused = nused;
    int save_inh = inh_msub, i, k, n, np = 0, ok = 0;
    double save_h = inh_h, save_er = inh_er, h, er;
    ScopeSave sc;
    FILE *f;
    char *buf = NULL, e2[256] = "";
    const char *b, *dot;
    long len;
    Comp *c;

    /* key: file and the variable values */
    snprintf(key, sizeof key, "%s", path);
    for (k = 0; k < ovr->n; k++) {
        char item[NAMELEN + 40];
        snprintf(item, sizeof item, "|%s=%.12g", ovr->name[k], ovr->v[k]);
        if (strlen(key) + strlen(item) < sizeof key) strcat(key, item);
    }
    for (i = 0; i < nsubdef; i++)
        if (!strcmp(subdef_key[i], key)) return subdef_name[i];
    for (i = 0; i < nsub_stack; i++)
        if (!strcmp(sub_stack[i], path)) {
            if (!err[0]) snprintf(err, errlen, "%s: sub-design %s uses itself "
                                  "(recursive hierarchy)", inst->name, path);
            return NULL;
        }
    if (nsub_stack >= MAXSUBDEPTH || nsubdef >= MAXSUBDEF) {
        if (!err[0]) snprintf(err, errlen, "%s: hierarchy too deep or too "
                              "many sub-circuits", inst->name);
        return NULL;
    }
    /* name: file stem, made unique */
    b = strrchr(path, '/');
    b = b ? b + 1 : path;
    dot = strrchr(b, '.');
    n = dot ? (int)(dot - b) : (int)strlen(b);
    if (n > NAMELEN - 6) n = NAMELEN - 6;
    for (i = 0; i < n; i++)
        stem[i] = isalnum((unsigned char)b[i]) ? b[i] : '_';
    stem[n] = 0;
    if (!isalpha((unsigned char)stem[0])) { memmove(stem + 1, stem, n + 1); stem[0] = 'S'; }

    f = fopen(path, "r");
    if (!f) {
        if (!err[0]) snprintf(err, errlen, "%s: cannot read %s", inst->name, path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    len = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc(len + 1);
    len = (long)fread(buf, 1, len, f);
    buf[len] = 0;
    fclose(f);

    /* the parent's substrate is inherited by a sub-design without MSUB */
    msub_params(&h, &er);
    inh_msub = have_msub();
    inh_h = h;
    inh_er = er;
    scope_save(&sc);

    ch = calloc(1, sizeof *ch);
    strlcpy0(ch->filename, path, sizeof ch->filename);
    strcpy(ch->title, "sub");
    D = ch;
    strlcpy0(sub_stack[nsub_stack++], path, PATH_MAX);
    if (!design_parse(buf, 0, e2, sizeof e2)) {
        if (!err[0]) snprintf(err, errlen, "%s: %s: %s", inst->name, path, e2);
        goto done;
    }
    hier_resolve_all();
    if (!hier_scope_from_design(ovr, bad, sizeof bad)) {
        if (!err[0]) snprintf(err, errlen, "%s: sub-design %s: cannot evaluate "
                              "variable %s", inst->name, b, bad);
        goto done;
    }
    cur_inst = NULL;
    ncur_inst = 0;
    if (!hier_prepare(err, errlen)) goto done;
    build_connectivity();
    /* pins: the ports, by number */
    for (c = D->comps; c; c = c->next)
        if (c->def->kind == CK_PORT) {
            int num = atoi(comp_param(c, "Num"));
            const char *nd = pin_node(c, 0);
            if (num < 1 || num > MAXPINS) {
                if (!err[0]) snprintf(err, errlen, "sub-design %s: port %s "
                                      "must be numbered 1..%d", b, c->name,
                                      MAXPINS);
                goto done;
            }
            if (!strcmp(nd, "0")) {
                if (!err[0]) snprintf(err, errlen, "sub-design %s: port %d is "
                                      "on the ground net", b, num);
                goto done;
            }
            strlcpy0(nodes[num - 1], nd, NAMELEN);
            if (num > np) np = num;
        }
    for (i = 0; i < np; i++)
        for (k = 0; k < i; k++)
            if (!strcmp(nodes[i], nodes[k])) {
                if (!err[0]) snprintf(err, errlen, "sub-design %s: ports %d and "
                                      "%d are on the same net", b, k + 1, i + 1);
                goto done;
            }
    {
        SBuf body = { NULL, 0, 0 };
        int dn = 0, dm = 0, dseen[64];
        char name[NAMELEN + 8];
        memset(dseen, 0, sizeof dseen);
        for (k = 1;; k++) {
            if (k == 1) snprintf(name, sizeof name, "%s", stem);
            else snprintf(name, sizeof name, "%s_%d", stem, k);
            for (i = 0; i < nsubdef; i++)
                if (!strcasecmp(subdef_name[i], name)) break;
            if (i == nsubdef) break;
        }
        incl_floor = nincluded;
        used_floor = nused;
        emit_elements(&body, err, errlen, 0, &dn, &dm, dseen);
        sb_add(&subs, "* sub-design %s\n.subckt %s", path, name);
        for (i = 0; i < np; i++) sb_add(&subs, " %s", nodes[i]);
        if (hier_scope_count()) {
            sb_add(&subs, " params:");
            for (i = 0; i < hier_scope_count(); i++) {
                const char *nm;
                double v;
                hier_scope_item(i, &nm, &v);
                sb_add(&subs, " %s=%.10g", nm, v);
            }
        }
        sb_add(&subs, "\n%s.ends %s\n", body.s ? body.s : "", name);
        free(body.s);
        strlcpy0(subdef_key[nsubdef], key, sizeof subdef_key[0]);
        strlcpy0(subdef_name[nsubdef], name, sizeof subdef_name[0]);
        nsubdef++;
        ok = 1;
    }
done:
    free(cur_inst);
    design_free_lists();
    free(ch);
    D = parent;
    free(buf);
    nsub_stack--;
    cur_inst = save_inst;
    ncur_inst = save_ninst;
    incl_floor = save_incl;
    used_floor = save_used;
    nincluded = save_nincl;
    nused = save_nused;
    inh_msub = save_inh;
    inh_h = save_h;
    inh_er = save_er;
    scope_restore(&sc);
    return ok ? subdef_name[nsubdef - 1] : NULL;
}

/* make the .subckt of every SUB of the current design D */
static int hier_prepare(char *err, int errlen)
{
    Comp *c;
    for (c = D->comps; c; c = c->next) {
        char path[PATH_MAX + 100];
        const CompDef *d;
        const char *nm;
        PVarList ovr;
        if (!hier_is_sub(c) || c->disabled) continue;
        if (!*comp_param(c, "File")) {
            if (!err[0]) snprintf(err, errlen, "%s: no sub-design file (File)",
                                  c->name);
            return 0;
        }
        d = hier_def_for(comp_param(c, "File"), D->filename, path, sizeof path);
        if (!d) {
            if (!err[0]) snprintf(err, errlen, "%s: cannot find sub-design %s",
                                  c->name, comp_param(c, "File"));
            return 0;
        }
        if (*hier_def_problem(d)) {
            if (!err[0]) snprintf(err, errlen, "%s: %s", c->name,
                                  hier_def_problem(d));
            return 0;
        }
        if (!d->npins) {
            if (!err[0]) snprintf(err, errlen, "%s: sub-design %s has no PORT",
                                  c->name, path);
            return 0;
        }
        if (!parse_overrides(c, &ovr, err, errlen)) return 0;
        nm = sub_define(c, path, &ovr, err, errlen);
        if (!nm) return 0;
        cur_inst = realloc(cur_inst, (ncur_inst + 1) * sizeof *cur_inst);
        cur_inst[ncur_inst].c = c;
        strlcpy0(cur_inst[ncur_inst].sub, nm, sizeof cur_inst[0].sub);
        ncur_inst++;
    }
    return 1;
}

static void sub_instance(SBuf *b, const Comp *c)
{
    char sname[NAMELEN + 4];
    int i;
    netlist_spice_name(c, sname, sizeof sname);
    for (i = 0; i < ncur_inst; i++)
        if (cur_inst[i].c == c) break;
    if (i == ncur_inst) return;
    sb_add(b, "%s", sname);
    for (i = 0; i < c->def->npins; i++) sb_add(b, " %s", pin_node(c, i));
    for (i = 0; i < ncur_inst; i++)
        if (cur_inst[i].c == c) sb_add(b, " %s\n", cur_inst[i].sub);
}

/* elements, model cards and raw SPICE lines of the current design D;
   top = 0 inside a sub-circuit: the ports are its pins and the
   options belong to the top level */
static void emit_elements(SBuf *b, char *err, int errlen, int top,
                          int *nport, int *maxport, int *portseen)
{
    Comp *c;
    int i;
    for (c = D->comps; c; c = c->next) {
        switch (c->def->kind) {
        case CK_NORMAL: {
            const char *mt = comp_model_type(c);
            int handled = 0;
            if (c->disabled) {
                sb_add(b, "* %s deactivated%s\n", c->name,
                       c->disabled == 2 ? " and shorted" : "");
                nl_has_off = 1;
                break;
            }
            if (hier_is_sub(c)) { sub_instance(b, c); break; }
            if (!strcmp(mt, "spice") && !*comp_param(c, "File")) {
                if (!err[0]) snprintf(err, errlen, "%s: no SPICE model file "
                                      "given (parameter File)", c->name);
                break;
            }
            /* S1P / S2P blocks and the parts with an S2P model; the
               package does not apply to them */
            if (snp_element(b, c, err, errlen)) break;
            if (pkg_begin(b, c, err, errlen) < 0) break;
            if (!strcmp(mt, "spice")) handled = ext_device(b, c, err, errlen);
            if (!handled && coupled_part(b, c, err, errlen)) handled = 1;
            if (!handled) {
                if (c->def->spice) {
                    if (!((!strcmp(c->def->name, "C") ||
                           !strcmp(c->def->name, "L")) && lossy_lc(b, c)))
                        expand_template(b, c);
                } else tline(b, c);
            }
            pkg_comp = NULL;
            break;
        }
        case CK_PORT: {
            char sn[NAMELEN + 4], z[64];
            const char *vac = comp_param(c, "Vac");
            int num = atoi(comp_param(c, "Num"));
            char acv[64];
            if (!top) break;
            netlist_spice_name(c, sn, sizeof sn);
            numval(comp_param(c, "Z"), z, sizeof z);
            if (!strcasecmp(vac, "auto") || !*vac)
                strcpy(acv, num == 1 ? "1" : "0");
            else
                numval(vac, acv, sizeof acv);
            sb_add(b, "%s %s 0 dc 0 ac %s portnum %d z0 %s\n", sn,
                   pin_node(c, 0), acv, num, z);
            (*nport)++;
            if (num >= 1 && num < 64) {
                if (portseen[num])
                    snprintf(err, errlen, "port number %d used twice", num);
                portseen[num] = 1;
                if (num > *maxport) *maxport = num;
            } else
                snprintf(err, errlen, "%s: port number must be 1..63",
                         c->name);
            break;
        }
        default:
            break;
        }
    }
    /* model cards: the built-in model only when it is the model in use */
    for (c = D->comps; c; c = c->next)
        if (c->def->kind == CK_NORMAL && c->def->modtype &&
            !strcmp(comp_model_type(c), "int"))
            model_card(b, c);
    /* raw spice and options */
    for (c = D->comps; c; c = c->next) {
        if (c->def->kind == CK_SPICE) {
            for (i = 0; i < c->def->nparams; i++)
                if (c->val[i][0]) sb_add(b, "%s\n", c->val[i]);
        } else if (c->def->kind == CK_OPTIONS && top) {
            const char *t = comp_param(c, "Temp"), *r = comp_param(c, "Reltol");
            const char *g = comp_param(c, "Gmin"), *o = comp_param(c, "Other");
            char v[64];
            sb_add(b, ".options");
            if (*t) { numval(t, v, sizeof v); sb_add(b, " temp=%s", v); }
            if (*r) { numval(r, v, sizeof v); sb_add(b, " reltol=%s", v); }
            if (*g) { numval(g, v, sizeof v); sb_add(b, " gmin=%s", v); }
            if (*o) sb_add(b, " %s", o);
            sb_add(b, "\n");
        }
    }
}

char *netlist_generate(const char *rawdir, char *err, int errlen)
{
    SBuf b = { NULL, 0, 0 };
    Comp *c;
    int i, nsim = 0, nport = 0, havesp = 0, nfloat, maxport = 0;
    int portseen[64];

    err[0] = 0;
    memset(portseen, 0, sizeof portseen);
    snp_count = 0;
    nincluded = 0;
    nused = 0;
    incl_floor = used_floor = 0;
    netlist_warning[0] = 0;
    /* hierarchy: the variables of this design, then the sub-circuits */
    inh_msub = 0;
    nsubdef = 0;
    nsub_stack = 0;
    free(subs.s);
    subs.s = NULL;
    subs.len = subs.cap = 0;
    free(cur_inst);
    cur_inst = NULL;
    ncur_inst = 0;
    nl_has_tran = 0;
    nl_has_off = 0;
    for (c = D->comps; c; c = c->next)
        if (comp_active_sim(c) && !strcmp(c->def->name, "TRAN"))
            nl_has_tran = 1;
    hier_scope_from_design(NULL, NULL, 0);
    hier_resolve_all();
    hier_prepare(err, errlen);
    nfloat = build_connectivity();

    sb_add(&b, "xMDS %s netlist : %s\n", XMDS_VERSION, D->title);
    /* parameters first */
    for (c = D->comps; c; c = c->next)
        if (c->def->kind == CK_VAR)
            for (i = 0; i < c->def->nparams; i++)
                if (c->val[i][0]) sb_add(&b, ".param %s\n", c->val[i]);
    if (subs.s) sb_add(&b, "%s", subs.s);

    emit_elements(&b, err, errlen, 1, &nport, &maxport, portseen);
    /* a deactivated part may leave a node without a path to ground */
    if (nl_has_off) sb_add(&b, ".options rshunt=1e12\n");
    /* control section : OP first, then the rest in schematic order */
    sb_add(&b, ".control\nset filetype=ascii\n");
    /* OpenMP threads of ngspice (SET > ngspice Threads, XMDS_THREADS) */
    if (sim_threads() > 0) sb_add(&b, "set num_threads=%d\n", sim_threads());
    for (c = D->comps; c; c = c->next)
        if (comp_active_sim(c) && !strcmp(c->def->name, "OP")) {
            sim_line(&b, c, rawdir);
            nsim++;
        }
    for (c = D->comps; c; c = c->next)
        if (comp_active_sim(c) && strcmp(c->def->name, "OP")) {
            sim_line(&b, c, rawdir);
            nsim++;
            if (!strcmp(c->def->name, "SP")) havesp = 1;
        }
    sb_add(&b, ".endc\n.end\n");

    if (!nsim && !err[0]) {
        int noff = 0;
        for (c = D->comps; c; c = c->next)
            if (c->def->kind == CK_SIM && c->disabled) noff++;
        if (noff)
            snprintf(err, errlen, "every simulation controller is deactivated "
                     "(PERFORM > Activate/Deactivate, key x)");
        else
            snprintf(err, errlen, "no simulation controller on the page "
                     "(insert one from the Simulation palette)");
    }
    if (havesp && !nport && !err[0])
        snprintf(err, errlen, "S-parameter analysis needs PORT components");
    if (netlist_warning[0] && !err[0]) status("%s", netlist_warning);
    if (havesp && !err[0])
        for (i = 1; i <= maxport; i++)
            if (!portseen[i]) {
                snprintf(err, errlen, "ports must be numbered 1..N "
                         "(port %d missing)", i);
                break;
            }
    if (nfloat && !err[0])
        snprintf(netlist_warning, sizeof netlist_warning,
                 "warning: %d unconnected pin(s)", nfloat);
    else if (snp_count && !err[0])
        for (c = D->comps; c; c = c->next) {
            double f1, f2;
            if (!comp_active_sim(c) || (strcmp(c->def->name, "AC") &&
                                           strcmp(c->def->name, "SP")))
                continue;
            if (!parse_value(comp_param(c, "Start"), &f1) ||
                !parse_value(comp_param(c, "Stop"), &f2))
                continue;
            if (f1 < snp_fmin * 0.999 || f2 > snp_fmax * 1.001) {
                snprintf(netlist_warning, sizeof netlist_warning,
                         "warning: %s sweeps outside the Touchstone data "
                         "(%g..%g Hz), values there are extrapolated",
                         c->name, snp_fmin, snp_fmax);
                break;
            }
        }
    return b.s;
}

/* ------------------------------------------------------------------
 * connectivity of the current design D for the artwork generator
 * (artwork.c): nets are identified by an integer, valid until the next
 * netlist_nets() call (on this or another design)
 * ------------------------------------------------------------------ */
void netlist_nets(void)
{
    merge_shorts = 0;           /* the artwork joins only real metal */
    build_connectivity();
    merge_shorts = 1;
}

int netlist_pin_net(const Comp *c, int pin)
{
    int x, y;
    comp_pin_pos(c, pin, &x, &y);
    return find(pt_get(x, y));
}

int netlist_net_gnd(int net)
{
    return pts[find(net)].gnd;
}

const char *netlist_net_name(int net)
{
    return names[find(net)];
}

/* the Params of a SUB, evaluated in the current scope */
int netlist_sub_overrides(const Comp *c, PVarList *o, char *err, int errlen)
{
    return parse_overrides(c, o, err, errlen);
}
