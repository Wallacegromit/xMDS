/*
 * xMDS - units.c : value parsing / formatting, small helpers,
 *                  microstrip line formulas (Hammerstad-Jensen).
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>
#include "xmds.h"

char *xstrdup(const char *s)
{
    size_t n;
    char *p;
    if (!s) s = "";
    n = strlen(s) + 1;
    p = malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

void strlcpy0(char *dst, const char *src, int n)
{
    if (n <= 0) return;
    if (!src) src = "";
    strncpy(dst, src, n - 1);
    dst[n - 1] = 0;
}

/*
 * Parse an engineering value.  Accepted scale suffixes:
 *   T G  M/MEG/meg (mega)  k K  m (milli)  u  n  p  f  a
 *   plus special length units: mil, cm, mm, um (result in meters)
 * Any trailing alphabetic unit (Hz, F, H, Ohm, V, A, s, ...) is ignored.
 * NOTE: unlike SPICE, an upper case "M" means mega (MDS convention).
 * Returns 1 if the whole string is a numeric value.
 */
int parse_value(const char *s, double *out)
{
    char *end;
    double v, mul = 1.0;
    const char *p;

    if (!s) return 0;
    while (isspace((unsigned char)*s)) s++;
    if (!*s) return 0;
    v = strtod(s, &end);
    if (end == s) return 0;
    p = end;
    while (*p == ' ') p++;
    if (!strncmp(p, "mil", 3)) { mul = 25.4e-6; p += 3; }
    else if (!strncmp(p, "cm", 2)) { mul = 1e-2; p += 2; }
    else if (!strncasecmp(p, "meg", 3)) { mul = 1e6; p += 3; }
    else {
        switch (*p) {
        case 'T': mul = 1e12; p++; break;
        case 'G': case 'g': mul = 1e9; p++; break;
        case 'M': mul = 1e6; p++; break;
        case 'k': case 'K': mul = 1e3; p++; break;
        case 'm': mul = 1e-3; p++; break;
        case 'u': case 'U': mul = 1e-6; p++; break;
        case 'n': case 'N': mul = 1e-9; p++; break;
        case 'p': case 'P': mul = 1e-12; p++; break;
        case 'f': case 'F':
            /* "F" alone is Farad, "f" is femto, "fF" femto-farad */
            if (*p == 'F' && !isalpha((unsigned char)p[1])) { p++; break; }
            mul = 1e-15; p++; break;
        case 'a': mul = 1e-18; p++; break;
        default: break;
        }
    }
    while (isalpha((unsigned char)*p)) p++;
    while (isspace((unsigned char)*p)) p++;
    if (*p) return 0;
    *out = v * mul;
    return 1;
}

void fmt_num(double v, char *buf, int buflen)
{
    snprintf(buf, buflen, "%.6g", v);
}

void fmt_eng(double v, const char *unit, char *buf, int buflen)
{
    static const char *pre[] = { "a", "f", "p", "n", "u", "m", "", "k",
                                 "M", "G", "T" };
    double a = fabs(v);
    int e = 0;
    if (!unit) unit = "";
    if (a == 0.0 || !isfinite(v)) {
        snprintf(buf, buflen, "%g%s%s", v, *unit ? " " : "", unit);
        return;
    }
    e = (int)floor(log10(a) / 3.0);
    if (e < -6) e = -6;
    if (e > 4) e = 4;
    snprintf(buf, buflen, "%.4g %s%s", v / pow(10.0, 3 * e), pre[e + 6], unit);
}

/* ---------------------------------------------------------------- */
/* microstrip (quasi static, zero thickness) Hammerstad & Jensen    */
/* ---------------------------------------------------------------- */
void microstrip_analyze(double w, double h, double er,
                        double *z0, double *eeff)
{
    double u = w / h, a, b, ee, f, zl;
    if (u <= 0) u = 1e-6;
    a = 1.0 + log((pow(u, 4) + pow(u / 52.0, 2)) / (pow(u, 4) + 0.432)) / 49.0
            + log(1.0 + pow(u / 18.1, 3)) / 18.7;
    b = 0.564 * pow((er - 0.9) / (er + 3.0), 0.053);
    ee = (er + 1.0) / 2.0 + (er - 1.0) / 2.0 * pow(1.0 + 10.0 / u, -a * b);
    f = 6.0 + (2.0 * M_PI - 6.0) * exp(-pow(30.666 / u, 0.7528));
    zl = 60.0 * log(f / u + sqrt(1.0 + 4.0 / (u * u)));
    if (eeff) *eeff = ee;
    if (z0) *z0 = zl / sqrt(ee);
}

/* width for a given z0 (bisection on the analysis formula) */
double microstrip_synth(double z0, double h, double er)
{
    double lo = 1e-4 * h, hi = 100.0 * h, mid = h, z;
    int i;
    for (i = 0; i < 200; i++) {
        mid = sqrt(lo * hi);
        microstrip_analyze(mid, h, er, &z, NULL);
        if (z > z0) lo = mid; else hi = mid;
        if (hi / lo < 1.0 + 1e-10) break;
    }
    return mid;
}

/* ---------------------------------------------------------------- */
/* microstrip discontinuities: quasi-static lumped equivalents      */
/* (closed-form fits collected in K.C. Gupta et al., "Microstrip    */
/* Lines and Slotlines", ch. 3).  All results in H and F.           */
/* ---------------------------------------------------------------- */
#define C0_MS 299792458.0

/* inductance per unit length of a line (H/m) */
static double ms_lw(double w, double h, double er)
{
    double z0, ee;
    microstrip_analyze(w, h, er, &z0, &ee);
    return z0 * sqrt(ee) / C0_MS;
}

/* width step W1 -> W2: series L1 (W1 side), shunt C, series L2 */
void ms_step(double w1, double w2, double h, double er,
             double *l1, double *l2, double *c)
{
    double wl = w1 > w2 ? w1 : w2, wn = w1 > w2 ? w2 : w1;
    double r, lg = log10(er), cs, ls, lw1, lw2;
    *l1 = *l2 = *c = 0.0;
    if (wn <= 0 || h <= 0) return;
    r = wl / wn;
    if (r < 1.0 + 1e-6) return;
#define STEPC(x) ((10.1 * lg + 2.33) * (x) - 12.6 * lg - 3.17)
    if (r < 1.5) cs = STEPC(1.5) * (r - 1.0) / 0.5;
    else if (r <= 3.5) cs = STEPC(r);
    else cs = STEPC(3.5) + 130.0 * log10(r / 3.5);
#undef STEPC
    if (cs < 0) cs = 0;
    *c = cs * 1e-12 * sqrt(w1 * w2);                       /* pF/m */
    ls = (40.5 * (r - 1.0) - 75.0 * log10(r) + 0.2 * (r - 1.0) * (r - 1.0))
         * 1e-9 * h;                                        /* nH/m */
    lw1 = ms_lw(w1, h, er);
    lw2 = ms_lw(w2, h, er);
    *l1 = ls * lw1 / (lw1 + lw2);
    *l2 = ls * lw2 / (lw1 + lw2);
}

/* 90 degree bends: series L on each arm, shunt C at the corner.
 * Kirschning, Jansen and Koster, "Measurement and computer-aided
 * modeling of microstrip discontinuities by an improved resonator
 * method", IEEE MTT-S Digest 1983 (the formulas of the Qucs MCORN and
 * MMBEND models).  Fitted for 0.2 <= W/H <= 6, 2.36 <= er <= 10.4,
 * f*H <= 12 GHz*mm.  C/W in pF/m, L/H in nH/m. */
void ms_corner(double w, double h, double er, double *l, double *c)
{
    double u = w / h;
    *c = ((10.35 * er + 2.5) * u + (2.6 * er + 5.64)) * 1e-12 * w;
    *l = 220.0 * (1.0 - 1.35 * exp(-0.18 * pow(u, 1.39))) * 1e-9 * h;
}

/* the same bend with a 50 % miter */
void ms_mbend(double w, double h, double er, double *l, double *c)
{
    double u = w / h;
    *c = ((3.93 * er + 0.62) * u + (7.6 * er + 3.80)) * 1e-12 * w;
    *l = 440.0 * (1.0 - 1.062 * exp(-0.177 * pow(u, 0.947))) * 1e-9 * h;
}

/* open-end capacitance (Kirschning, Jansen and Koster 1981, the Qucs
 * MOPEN "Kirschning" model, quasi-static): length extension dl, then
 * C = dl*sqrt(ee)/(c*Z0) */
double ms_open_cap(double w, double h, double er)
{
    double z0, ee, u = w / h, q1, q2, q3, q4, q5, q6, q7, dl;
    microstrip_analyze(w, h, er, &z0, &ee);
    q6 = pow(ee, 0.81);
    q7 = pow(u, 0.8544);
    q1 = 0.434907 * (q6 + 0.26) / (q6 - 0.189) * (q7 + 0.236) / (q7 + 0.87);
    q2 = pow(u, 0.371) / (2.358 * er + 1.0) + 1.0;
    q3 = atan(0.084 * pow(u, 1.9413 / q2)) * 0.5274 / pow(ee, 0.9236) + 1.0;
    q4 = 0.0377 * (6.0 - 5.0 * exp(0.036 * (1.0 - er))) *
         atan(0.067 * pow(u, 1.456)) + 1.0;
    q5 = 1.0 - 0.218 * exp(-7.5 * u);
    dl = q1 * q3 * q5 / q4 * h;
    return dl * sqrt(ee) / C0_MS / z0;
}

/* series gap S between strips W1 and W2: pi network, C1 to ground at
 * pin 1, Cs in series, C2 to ground at pin 2.  Kirschning, Jansen and
 * Koster 1983 (the Qucs MGAP model); fitted for 1 <= W2/W1 <= 3,
 * 0.1 <= W/H <= 3, 0.1 <= S/H <= 2, 6 <= er <= 13. */
void ms_gap(double w1, double w2, double s, double h, double er,
            double *c1, double *c2, double *cs)
{
    double ca, cb, r, u, g, q1, q2, q3, q4, q5;
    int flip = 0;
    *c1 = *c2 = *cs = 0.0;
    if (w1 <= 0 || w2 <= 0 || s <= 0 || h <= 0) return;
    if (w2 < w1) { double t = w1; w1 = w2; w2 = t; flip = 1; }
    ca = ms_open_cap(w1, h, er);
    cb = ms_open_cap(w2, h, er);
    r = w2 / w1; u = w1 / h; g = s / h;
    q5 = 1.23 / (1.0 + 0.12 * pow(r - 1.0, 0.9));
    q1 = 0.04598 * (0.03 + pow(u, q5)) * (0.272 + 0.07 * er);
    q2 = 0.107 * (u + 9.0) * pow(g, 3.23) +
         2.09 * pow(g, 1.05) * (1.5 + 0.3 * u) / (1.0 + 0.6 * u);
    q3 = exp(-0.5978 * pow(r, 1.35)) - 0.55;
    q4 = exp(-0.5978 * pow(r, -1.35)) - 0.55;
    *cs = 5e-10 * h * exp(-1.86 * g) * q1 *
          (1.0 + 4.19 * (1.0 - exp(-0.785 * sqrt(1.0 / u) * r)));
    ca *= (q2 + q3) / (q2 + 1.0);
    cb *= (q2 + q4) / (q2 + 1.0);
    if (flip) { *c1 = cb; *c2 = ca; } else { *c1 = ca; *c2 = cb; }
}

/* T junction, main line W1 (arm 1) / W2 (arm 2), branch W3:
 * series La, Lb on the main arms, Ls on the branch, shunt C */
void ms_tee(double w1, double w2, double w3, double h, double er,
            double *la, double *lb, double *ls, double *c)
{
    double wm = 0.5 * (w1 + w2), um = wm / h, us = w3 / h;
    double z0m, eem, ee99, cw, k1;
    if (um < 0.05) um = 0.05;
    if (us < 0.05) us = 0.05;
    microstrip_analyze(wm, h, er, &z0m, &eem);
    microstrip_analyze(wm, h, 9.9, NULL, &ee99);
    /* fit made for er = 9.9, scaled with the effective permittivity */
    cw = 100.0 / tanh(0.0072 * z0m) + 0.64 * z0m - 261.0;   /* pF/m */
    *c = cw * 1e-12 * wm * eem / ee99;
    k1 = -us * (us * (-0.016 * um + 0.064) + 0.016 / um);
    *la = k1 * h * ms_lw(w1, h, er);
    *lb = k1 * h * ms_lw(w2, h, er);
    *ls = ((0.12 * um - 0.47) * us + 0.195 * um - 0.357
           + 0.0283 * sin(M_PI * um - 0.75 * M_PI)) * h * ms_lw(w3, h, er);
}

/* ------------------------------------------------------------------
 * Planar spiral inductor on a microstrip substrate.
 * Free-space inductance: current-sheet expression of Mohan, del Mar
 * Hershenson, Boyd and Lee, IEEE JSSC 34(10), 1999 (also used by the
 * Qucs SPIRALIND model).  The ground plane at distance hg lowers it: the
 * spiral is replaced by n coaxial loops of equivalent radius and the
 * mutual inductance with their image at 2*hg (opposite current) is
 * subtracted, in proportion to the inductance of the same loop model.
 * ------------------------------------------------------------------ */
#define MU0 1.25663706212e-6

/* complete elliptic integrals K(k), E(k) by the AGM */
static void ellip_ke(double k, double *K, double *E)
{
    double a = 1.0, b = sqrt(1.0 - k * k), c = k, s = 0.5 * k * k, p = 0.5;
    int i;
    for (i = 0; i < 40 && fabs(c) > 1e-15; i++) {
        double an = 0.5 * (a + b);
        c = 0.5 * (a - b);
        b = sqrt(a * b);
        a = an;
        p *= 2.0;
        s += p * c * c;
    }
    *K = M_PI / (2.0 * a);
    *E = *K * (1.0 - s);
}

/* mutual inductance of two coaxial circular loops, radii a, b, spacing d */
static double loop_mutual(double a, double b, double d)
{
    double k2 = 4.0 * a * b / ((a + b) * (a + b) + d * d), k, K, E;
    if (k2 >= 1.0) k2 = 1.0 - 1e-12;
    k = sqrt(k2);
    ellip_ke(k, &K, &E);
    return MU0 * sqrt(a * b) * ((2.0 / k - k) * K - 2.0 / k * E);
}

int spiral_calc(const char *shape, double n, double di, double w, double s,
                double t, double sigma, double h, double er, double hg,
                SpiralResult *r)
{
    /* Mohan c1..c4, perimeter / diameter, equivalent loop radius / d */
    static const struct { const char *nm; double c1, c2, c3, c4, per, rf; } g[] = {
        { "square", 1.27, 2.07, 0.18, 0.13, 4.0,             0.600 },
        { "hex",    1.09, 2.23, 0.00, 0.17, 3.4641016151377, 0.525 },
        { "oct",    1.07, 2.29, 0.00, 0.19, 3.3137084989848, 0.520 },
        { "circ",   1.00, 2.46, 0.00, 0.20, M_PI,            0.500 },
    };
    int k, i, j, nn;
    double rho, ra[64], wt[64], lself = 0, lmut = 0, limg = 0, gmd, z0, ee;

    memset(r, 0, sizeof *r);
    for (k = 0; k < 4; k++)
        if (!strncasecmp(shape, g[k].nm, 3)) break;
    if (k == 4 || n < 1.0 || n > 60.0 || w <= 0 || s < 0 || di <= 0 || t <= 0)
        return 0;
    r->dout = di + 2.0 * n * w + 2.0 * (n - 1.0) * s;
    r->davg = 0.5 * (di + r->dout);
    rho = (r->dout - di) / (r->dout + di);
    r->lfree = MU0 * n * n * r->davg * g[k].c1 / 2.0 *
               (log(g[k].c2 / rho) + g[k].c3 * rho + g[k].c4 * rho * rho);
    /* loop model: turn i at diameter di + w + 2 i (w + s) */
    nn = (int)ceil(n - 1e-9);
    gmd = 0.2235 * (w + t);
    r->len = 0;
    for (i = 0; i < nn; i++) {
        double d = di + w + 2.0 * i * (w + s);
        wt[i] = (i == nn - 1 && n < nn) ? n - (nn - 1) : 1.0;
        ra[i] = g[k].rf * d;
        r->len += wt[i] * g[k].per * d;
    }
    for (i = 0; i < nn; i++) {
        lself += wt[i] * wt[i] * MU0 * ra[i] * (log(8.0 * ra[i] / gmd) - 2.0);
        for (j = 0; j < nn; j++) {
            if (j != i) lmut += wt[i] * wt[j] * loop_mutual(ra[i], ra[j], 0.0);
            if (hg > 0) limg += wt[i] * wt[j] * loop_mutual(ra[i], ra[j], 2.0 * hg);
        }
    }
    r->gfactor = 1.0 - limg / (lself + lmut);
    if (r->gfactor < 0.05) r->gfactor = 0.05;
    r->l = r->lfree * r->gfactor;
    /* losses: DC resistance, current crowding at the corners (as in
       Qucs), skin effect on the side facing the ground */
    r->rdc = r->len / (sigma * w * t);
    r->kcrowd = 1.0 + 0.333 * pow(1.0 + s / w, -1.7);
    r->kskin = t * t * M_PI * MU0 * sigma;
    /* capacitance of the trace to the ground plane (microstrip of width w) */
    if (hg > 0) {
        microstrip_analyze(w, hg, er, &z0, &ee);
        r->cg = r->len * sqrt(ee) / (299792458.0 * z0);
    }
    (void)h;
    return 1;
}

/* capacitance of a rectangular pad (length l, width w) to the ground */
double pad_cap(double w, double l, double h, double er)
{
    double z0, ee;
    microstrip_analyze(w, h, er, &z0, &ee);
    return l * sqrt(ee) / (299792458.0 * z0);
}

/* ------------------------------------------------------------------
 * Symmetric coupled microstrip lines, zero thickness: even and odd
 * mode effective permittivity and impedance (impedance of one strip
 * to ground in each mode), Kirschning and Jansen, IEEE Trans. MTT-32,
 * 1984 (the default "Kirschning" static model of the Qucs MCOUPLED).
 * Fitted for 0.1 <= W/H <= 10, 0.1 <= S/H <= 10, 1 <= er <= 18,
 * about 1 % accuracy.
 * ------------------------------------------------------------------ */
void mcoupled_analyze(double w, double s, double h, double er,
                      double *zle, double *zlo, double *eee, double *eeo)
{
    const double eta0 = 376.730313668;
    double u = w / h, g = s / h, v, ee, zl1, d, bo, co, ao;
    double q1, q2, q3, q4, q5, q6, q7, q8, q9, q10;

    if (u <= 0) u = 1e-6;
    if (g <= 0) g = 1e-6;
    v = u * (20 + g * g) / (10 + g * g) + g * exp(-g);
    microstrip_analyze(v * h, h, er, NULL, eee);
    microstrip_analyze(w, h, er, &zl1, &ee);
    d = 0.593 + 0.694 * exp(-0.562 * u);
    bo = 0.747 * er / (0.15 + er);
    co = bo - (bo - 0.207) * exp(-0.414 * u);
    ao = 0.7287 * (ee - (er + 1) / 2) * (1 - exp(-0.179 * u));
    *eeo = ((er + 1) / 2 + ao - ee) * exp(-co * pow(g, d)) + ee;

    q1 = 0.8695 * pow(u, 0.194);
    q2 = 1 + 0.7519 * g + 0.189 * pow(g, 2.31);
    q3 = 0.1975 + pow(16.6 + pow(8.4 / g, 6.), -0.387) +
         log(pow(g, 10.) / (1 + pow(g / 3.4, 10.))) / 241;
    q4 = q1 / q2 * 2 /
         (exp(-g) * pow(u, q3) + (2 - exp(-g)) * pow(u, -q3));
    *zle = sqrt(ee / *eee) * zl1 / (1 - zl1 * sqrt(ee) * q4 / eta0);
    q5 = 1.794 + 1.14 * log(1 + 0.638 / (g + 0.517 * pow(g, 2.43)));
    q6 = 0.2305 + log(pow(g, 10.) / (1 + pow(g / 5.8, 10.))) / 281.3 +
         log(1 + 0.598 * pow(g, 1.154)) / 5.1;
    q7 = (10 + 190 * g * g) / (1 + 82.3 * g * g * g);
    q8 = exp(-6.5 - 0.95 * log(g) - pow(g / 0.15, 5.));
    q9 = log(q7) * (q8 + 1 / 16.5);
    q10 = (q2 * q4 - q5 * exp(log(u) * q6 * pow(u, -q9))) / q2;
    *zlo = sqrt(ee / *eeo) * zl1 / (1 - zl1 * sqrt(ee) * q10 / eta0);
}
