/*
 * xMDS - expr.c : complex vector expression evaluator for traces
 *
 *   grammar:  expr  := term  (('+'|'-') term)*
 *             term  := unary (('*'|'/') unary)*
 *             unary := '-' unary | power
 *             power := prim ['^' unary]
 *             prim  := number | name | func '(' args ')' | '(' expr ')'
 *
 *   names  : any vector of the dataset (v(out), i(v1), frequency ...),
 *            a bare node name (out -> v(out)), S21 / S(2,1) / Y11 / Z22,
 *            freq, time, pi, j
 *   funcs  : db db10 dbm mag abs phase phaserad real imag conj sqrt exp
 *            ln log10 sin cos tan vswr zin yin gd unwrap deriv rollett
 *
 *   rollett()               Rollett stability factor K of ports 1-2
 *   rollett(i, j)           the same between ports i and j
 *   rollett(S11,S12,S21,S22) of any four S-parameter expressions
 *       K = (1 - |S11|^2 - |S22|^2 + |D|^2) / (2 |S12 S21|),
 *       D = S11 S22 - S12 S21; unconditionally stable if K > 1, |D| < 1
 *   gmax(), gmax(i, j)      maximum available gain (K > 1) or maximum
 *                           stable gain (K <= 1), dB
 *
 * Circles in the reflection plane at one frequency f (a number of the
 * sweep range, interpolated between its points), ports 1-2 unless i, j
 * are given; only the arc inside the Smith chart (|G| <= 1) is returned,
 * counter-clockwise; a stability circle tells its unstable side (hatch)
 * or, outside the chart, whether the whole chart is stable (chartstab):
 *   stabin(f [,i,j])        input (source) plane stability circle
 *   stabout(f [,i,j])       output (load) plane stability circle
 *   gainin(G, f [,i,j])     available gain circle of G dB (source plane)
 *   gainout(G, f [,i,j])    power gain circle of G dB (load plane)
 *   nfcirc(NF, f)           noise figure circle of NF dB (source plane),
 *                           from the noise data (nfmin gopt rn vectors)
 *   nfcirc(NF, NFmin, Gopt, Rn)  the same from given noise parameters
 *                           (dB, dB, complex, Ohms for Z0 = 50)
 *   nf(), nf(Gs)            noise figure (dB) over the sweep for a source
 *                           of reflection Gs (default 0)
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>
#include "xmds.h"
#include <complex.h>
#undef complex          /* Dataset has a field of that name */

typedef struct {
    const char *s;
    const Dataset *ds;
    char *err;
    int errlen;
    int failed;
} P;

void cvec_free(CVec *v)
{
    free(v->re);
    free(v->im);
    v->re = v->im = NULL;
    v->n = 0;
}

static CVec cv_alloc(int n)
{
    CVec v;
    v.n = n;
    v.re = calloc(n ? n : 1, sizeof(double));
    v.im = calloc(n ? n : 1, sizeof(double));
    v.iscomplex = 0;
    v.curve = 0;
    v.hatch = v.chartstab = 0;
    return v;
}

static CVec cv_scalar(double re, double im)
{
    CVec v = cv_alloc(1);
    v.re[0] = re;
    v.im[0] = im;
    v.iscomplex = im != 0.0;
    return v;
}

static void fail(P *p, const char *msg, const char *arg)
{
    if (!p->failed)
        snprintf(p->err, p->errlen, "%s%s%s", msg, arg ? ": " : "",
                 arg ? arg : "");
    p->failed = 1;
}

static void skipws(P *p)
{
    while (isspace((unsigned char)*p->s)) p->s++;
}

static CVec parse_expr(P *p);

/* element-wise binary op with broadcasting */
static CVec binop(P *p, CVec a, CVec b, int op)
{
    int n, i;
    CVec r;
    if (a.n != b.n && a.n != 1 && b.n != 1) {
        fail(p, "vector length mismatch", NULL);
        cvec_free(&a); cvec_free(&b);
        return cv_scalar(0, 0);
    }
    n = a.n > b.n ? a.n : b.n;
    if (a.n == 0 || b.n == 0) n = 0;            /* empty curve */
    r = cv_alloc(n);
    r.iscomplex = a.iscomplex || b.iscomplex;
    r.curve = a.curve || b.curve;
    r.hatch = a.hatch ? a.hatch : b.hatch;
    r.chartstab = a.chartstab ? a.chartstab : b.chartstab;
    for (i = 0; i < n; i++) {
        double ar = a.re[a.n == 1 ? 0 : i], ai = a.im[a.n == 1 ? 0 : i];
        double br = b.re[b.n == 1 ? 0 : i], bi = b.im[b.n == 1 ? 0 : i];
        switch (op) {
        case '+': r.re[i] = ar + br; r.im[i] = ai + bi; break;
        case '-': r.re[i] = ar - br; r.im[i] = ai - bi; break;
        case '*': r.re[i] = ar * br - ai * bi; r.im[i] = ar * bi + ai * br; break;
        case '/': {
            double d = br * br + bi * bi;
            if (d == 0) { r.re[i] = HUGE_VAL; r.im[i] = 0; }
            else {
                r.re[i] = (ar * br + ai * bi) / d;
                r.im[i] = (ai * br - ar * bi) / d;
            }
            break;
        }
        case '^': {
            if (ai == 0 && bi == 0 && (ar >= 0 || br == floor(br))) {
                r.re[i] = pow(ar, br); r.im[i] = 0;
            } else {
                double lm = log(hypot(ar, ai)), ph = atan2(ai, ar);
                double er = br * lm - bi * ph, ei = bi * lm + br * ph;
                r.re[i] = exp(er) * cos(ei); r.im[i] = exp(er) * sin(ei);
            }
            break;
        }
        }
    }
    cvec_free(&a);
    cvec_free(&b);
    return r;
}

static CVec lookup_var(P *p, const char *name)
{
    const Dataset *ds = p->ds;
    char alt[128];
    int k = -1, i;
    CVec v;

    if (!ds) { fail(p, "no simulation data", NULL); return cv_scalar(0, 0); }
    k = dataset_var(ds, name);
    if (k < 0) {
        snprintf(alt, sizeof alt, "v(%s)", name);
        k = dataset_var(ds, alt);
    }
    if (k < 0 && strlen(name) == 3 &&
        strchr("SsYyZz", name[0]) && isdigit((unsigned char)name[1]) &&
        isdigit((unsigned char)name[2])) {
        snprintf(alt, sizeof alt, "%c_%c_%c", tolower((unsigned char)name[0]),
                 name[1], name[2]);
        k = dataset_var(ds, alt);
        if (k < 0) {
            snprintf(alt, sizeof alt, "v(%c_%c_%c)",
                     tolower((unsigned char)name[0]), name[1], name[2]);
            k = dataset_var(ds, alt);
        }
    }
    if (k < 0 && (!strcasecmp(name, "freq") || !strcasecmp(name, "time") ||
                  !strcasecmp(name, "x") || !strcasecmp(name, "scale"))) {
        if (ds->npts > 1) k = 0;
    }
    if (k < 0) { fail(p, "unknown vector", name); return cv_scalar(0, 0); }
    v = cv_alloc(ds->npts);
    for (i = 0; i < ds->npts; i++) {
        v.re[i] = ds->re[k][i];
        v.im[i] = ds->im[k][i];
        if (v.im[i] != 0) v.iscomplex = 1;
    }
    if (ds->complex) v.iscomplex = 1;
    return v;
}

static CVec scale_vec(P *p)
{
    const Dataset *ds = p->ds;
    CVec v;
    int i;
    if (!ds || ds->npts < 2) return cv_scalar(0, 0);
    v = cv_alloc(ds->npts);
    for (i = 0; i < ds->npts; i++) v.re[i] = ds->re[0][i];
    return v;
}

static CVec lookup_var(P *p, const char *name);

/* Rollett stability factor: see the header */
static CVec rollett(P *p, CVec *a, int na)
{
    CVec s[4], r;
    int i, n, k;
    if (na == 0 || na == 2) {
        int pi = 1, pj = 2;
        if (na == 2) {
            int ok = a[0].n == 1 && a[1].n == 1 &&
                     a[0].re[0] == floor(a[0].re[0]) &&
                     a[1].re[0] == floor(a[1].re[0]);
            pi = ok ? (int)a[0].re[0] : 0;
            pj = ok ? (int)a[1].re[0] : 0;
            cvec_free(&a[0]);
            cvec_free(&a[1]);
        }
        if (pi < 1 || pj < 1 || pi > 99 || pj > 99 || pi == pj) {
            fail(p, "rollett: use rollett(), rollett(i,j) with two port "
                 "numbers, or rollett(S11,S12,S21,S22)", NULL);
            return cv_scalar(0, 0);
        }
        for (k = 0; k < 4; k++) {
            char nm[32];
            snprintf(nm, sizeof nm, "s_%d_%d", k < 2 ? pi : pj,
                     k == 0 || k == 2 ? pi : pj);
            if (p->ds && dataset_var(p->ds, nm) < 0) {
                char alt[40];
                snprintf(alt, sizeof alt, "v(%s)", nm);
                if (dataset_var(p->ds, alt) < 0) {
                    for (i = 0; i < k; i++) cvec_free(&s[i]);
                    char m[96];
                    snprintf(m, sizeof m, "rollett: no S-parameters between "
                             "ports %d and %d in this dataset", pi, pj);
                    fail(p, m, NULL);
                    return cv_scalar(0, 0);
                }
            }
            s[k] = lookup_var(p, nm);
        }
    } else if (na == 4) {
        for (k = 0; k < 4; k++) s[k] = a[k];
    } else {
        for (k = 0; k < na; k++) cvec_free(&a[k]);
        fail(p, "rollett: use rollett(), rollett(i,j) with two port "
             "numbers, or rollett(S11,S12,S21,S22)", NULL);
        return cv_scalar(0, 0);
    }
    n = 1;
    for (k = 0; k < 4; k++) {
        if (s[k].n != 1 && n != 1 && s[k].n != n) {
            for (k = 0; k < 4; k++) cvec_free(&s[k]);
            fail(p, "vector length mismatch", NULL);
            return cv_scalar(0, 0);
        }
        if (s[k].n > n) n = s[k].n;
    }
    r = cv_alloc(n);
    for (i = 0; i < n; i++) {
#define SR(k) s[k].re[s[k].n == 1 ? 0 : i]
#define SI(k) s[k].im[s[k].n == 1 ? 0 : i]
        /* s[0]=S11 s[1]=S12 s[2]=S21 s[3]=S22 */
        double dr = SR(0) * SR(3) - SI(0) * SI(3)
                  - (SR(1) * SR(2) - SI(1) * SI(2));
        double di = SR(0) * SI(3) + SI(0) * SR(3)
                  - (SR(1) * SI(2) + SI(1) * SR(2));
        double m11 = SR(0) * SR(0) + SI(0) * SI(0);
        double m22 = SR(3) * SR(3) + SI(3) * SI(3);
        double den = 2 * hypot(SR(1), SI(1)) * hypot(SR(2), SI(2));
        double num = 1 - m11 - m22 + dr * dr + di * di;
#undef SR
#undef SI
        r.re[i] = den > 0 ? num / den : HUGE_VAL;
    }
    for (k = 0; k < 4; k++) cvec_free(&s[k]);
    return r;
}

/* index of the vector S(i,j) in the dataset, -1 if absent */
static int s_index(const Dataset *ds, int i, int j)
{
    char nm[32], alt[40];
    int k;
    snprintf(nm, sizeof nm, "s_%d_%d", i, j);
    k = dataset_var(ds, nm);
    if (k < 0) {
        snprintf(alt, sizeof alt, "v(%s)", nm);
        k = dataset_var(ds, alt);
    }
    return k;
}

/* port numbers from arguments a[0], a[1] (integers); 1, 2 if absent */
static int get_ports(P *p, const char *fn, CVec *a, int na, int *pi, int *pj)
{
    *pi = 1;
    *pj = 2;
    if (na == 2) {
        if (a[0].n != 1 || a[1].n != 1 || a[0].re[0] != floor(a[0].re[0]) ||
            a[1].re[0] != floor(a[1].re[0])) *pi = *pj = 0;
        else {
            *pi = (int)a[0].re[0];
            *pj = (int)a[1].re[0];
        }
    } else if (na != 0)
        *pi = *pj = 0;
    if (*pi < 1 || *pj < 1 || *pi > 99 || *pj > 99 || *pi == *pj) {
        char m[96];
        snprintf(m, sizeof m, "%s: the ports must be two different port "
                 "numbers", fn);
        fail(p, m, NULL);
        return 0;
    }
    return 1;
}

/* S11 S12 S21 S22 of ports i, j at frequency f, interpolated */
static CVec circle_arc(double _Complex c, double r);

/* position of frequency f in the sweep of the dataset: interval a and
   fraction t; 0 (with a message) outside the sweep */
static int freq_pos(P *p, const char *fn, double f, int *ap, double *tp)
{
    const Dataset *ds = p->ds;
    const double *x;
    double lo, hi, t;
    int n, a;
    char m[128];
    if (!ds || ds->npts < 2) {
        snprintf(m, sizeof m, "%s: a frequency sweep is needed", fn);
        fail(p, m, NULL);
        return 0;
    }
    n = ds->npts;
    x = ds->re[0];
    lo = x[0] < x[n - 1] ? x[0] : x[n - 1];
    hi = x[0] < x[n - 1] ? x[n - 1] : x[0];
    if (!(f >= lo * (1 - 1e-9) && f <= hi * (1 + 1e-9))) {
        char fs[32], l1[32], h1[32];
        fmt_eng(f, "Hz", fs, sizeof fs);
        fmt_eng(lo, "Hz", l1, sizeof l1);
        fmt_eng(hi, "Hz", h1, sizeof h1);
        snprintf(m, sizeof m, "%s: %s is outside the sweep (%s to %s)",
                 fn, fs, l1, h1);
        fail(p, m, NULL);
        return 0;
    }
    for (a = 0; a < n - 2; a++)
        if ((f - x[a]) * (f - x[a + 1]) <= 0) break;
    t = x[a + 1] != x[a] ? (f - x[a]) / (x[a + 1] - x[a]) : 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    *ap = a;
    *tp = t;
    return 1;
}

/* vector k of the dataset at interval a, fraction t */
static double _Complex vec_at(const Dataset *ds, int k, int a, double t)
{
    const double *re = ds->re[k], *im = ds->im[k];
    return (re[a] + t * (re[a + 1] - re[a])) +
           I * (im[a] + t * (im[a + 1] - im[a]));
}

/* S11 S12 S21 S22 of ports i, j at frequency f, interpolated */
static int s_at(P *p, const char *fn, double f, int pi, int pj,
                double _Complex s[4])
{
    const Dataset *ds = p->ds;
    int idx[4], k, a;
    double t;
    char m[128];
    if (!freq_pos(p, fn, f, &a, &t)) return 0;
    for (k = 0; k < 4; k++) {
        idx[k] = s_index(ds, k < 2 ? pi : pj, k == 0 || k == 2 ? pi : pj);
        if (idx[k] < 0) {
            snprintf(m, sizeof m, "%s: no S-parameters between ports %d and "
                     "%d in this dataset", fn, pi, pj);
            fail(p, m, NULL);
            return 0;
        }
    }
    for (k = 0; k < 4; k++) s[k] = vec_at(ds, idx[k], a, t);
    return 1;
}

/* reference impedance of the dataset */
static double ds_z0(const Dataset *ds)
{
    return ds && ds->imported && ds->z0 > 0 ? ds->z0 : 50.0;
}

/* noise parameters of the dataset: indexes of nfmin, gopt, rn */
static int noise_idx(P *p, const char *fn, int k[3])
{
    static const char *nm[3] = { "nfmin", "gopt", "rn" };
    int i;
    for (i = 0; i < 3; i++)
        if (!p->ds || (k[i] = dataset_var(p->ds, nm[i])) < 0) {
            char m[160];
            snprintf(m, sizeof m, "%s: no noise parameters in this dataset "
                     "(they come from the noise block of a .s2p file)", fn);
            fail(p, m, NULL);
            return 0;
        }
    return 1;
}

/* constant noise figure circle: F, Fmin linear, rn = Rn / Z0 */
static CVec nf_circle(P *p, double F, double Fmin, double _Complex go,
                      double rn)
{
    double N, r;
    double _Complex c;
    if (!(rn > 0) || !(Fmin >= 1) || !isfinite(creal(go)) || cabs(go) >= 1) {
        fail(p, "nfcirc: invalid noise parameters", NULL);
        return cv_scalar(0, 0);
    }
    if (F < Fmin * (1 - 1e-12)) {
        char m[96];
        snprintf(m, sizeof m, "nfcirc: %.3f dB is below NFmin (%.3f dB)",
                 10 * log10(F), 10 * log10(Fmin));
        fail(p, m, NULL);
        return cv_scalar(0, 0);
    }
    N = (F - Fmin) / (4 * rn) * pow(cabs(1 + go), 2);
    c = go / (1 + N);
    r = sqrt(fmax(0, N * (N + 1 - pow(cabs(go), 2)))) / (1 + N);
    return circle_arc(c, r);
}

/* nfcirc(NF, f) from the noise data, nfcirc(NF, NFmin, Gopt, Rn) */
static CVec nfcirc(P *p, CVec *a, int na)
{
    CVec r;
    int k;
    if (na == 2 || na == 4) {
        for (k = 0; k < na; k++)
            if (a[k].n != 1) {
                fail(p, "nfcirc: the arguments must be numbers", NULL);
                goto out;
            }
    }
    if (na == 2) {
        int idx[3], ia;
        double t, nfmin, rn;
        double _Complex go;
        if (!noise_idx(p, "nfcirc", idx) ||
            !freq_pos(p, "nfcirc", a[1].re[0], &ia, &t)) goto out;
        nfmin = creal(vec_at(p->ds, idx[0], ia, t));
        go = vec_at(p->ds, idx[1], ia, t);
        rn = creal(vec_at(p->ds, idx[2], ia, t));
        if (!isfinite(nfmin)) {
            char fs[32], m[96];
            fmt_eng(a[1].re[0], "Hz", fs, sizeof fs);
            snprintf(m, sizeof m, "nfcirc: no noise data at %s", fs);
            fail(p, m, NULL);
            goto out;
        }
        r = nf_circle(p, pow(10, a[0].re[0] / 10), pow(10, nfmin / 10), go,
                      rn / ds_z0(p->ds));
    } else if (na == 4) {
        r = nf_circle(p, pow(10, a[0].re[0] / 10), pow(10, a[1].re[0] / 10),
                      a[2].re[0] + I * a[2].im[0], a[3].re[0] / 50.0);
    } else {
        fail(p, "nfcirc: use nfcirc(NF, f) or nfcirc(NF, NFmin, Gopt, Rn)",
             NULL);
        goto out;
    }
    for (k = 0; k < na; k++) cvec_free(&a[k]);
    return r;
out:
    for (k = 0; k < na; k++) cvec_free(&a[k]);
    return cv_scalar(0, 0);
}

/* nf(), nf(Gs): noise figure (dB) over the sweep for a source of
   reflection Gs (default 0: the reference impedance) */
static CVec nf_vec(P *p, CVec *a, int na)
{
    int idx[3], i, k;
    double z0;
    CVec r;
    if (na > 1) {
        for (k = 0; k < na; k++) cvec_free(&a[k]);
        fail(p, "nf: use nf() or nf(Gs)", NULL);
        return cv_scalar(0, 0);
    }
    if (!noise_idx(p, "nf", idx)) {
        for (k = 0; k < na; k++) cvec_free(&a[k]);
        return cv_scalar(0, 0);
    }
    if (na == 1 && a[0].n != 1 && a[0].n != p->ds->npts) {
        cvec_free(&a[0]);
        fail(p, "vector length mismatch", NULL);
        return cv_scalar(0, 0);
    }
    z0 = ds_z0(p->ds);
    r = cv_alloc(p->ds->npts);
    for (i = 0; i < p->ds->npts; i++) {
        double fmin = pow(10, p->ds->re[idx[0]][i] / 10);
        double _Complex go = p->ds->re[idx[1]][i] + I * p->ds->im[idx[1]][i];
        double rn = p->ds->re[idx[2]][i] / z0;
        double _Complex gs = 0;
        if (na == 1) {
            int j = a[0].n == 1 ? 0 : i;
            gs = a[0].re[j] + I * a[0].im[j];
        }
        if (!isfinite(fmin) || cabs(gs) >= 1) { r.re[i] = NAN; continue; }
        r.re[i] = 10 * log10(fmin + 4 * rn * pow(cabs(gs - go), 2) /
                             ((1 - pow(cabs(gs), 2)) * pow(cabs(1 + go), 2)));
    }
    if (na == 1) cvec_free(&a[0]);
    return r;
}

/* the arc of the circle (c, r) inside the unit circle, as a curve */
static CVec circle_arc(double _Complex c, double r)
{
    const int N = 360;
    double mc = cabs(c), t0 = 0, t1 = 2 * M_PI, ph = carg(c);
    CVec v;
    int i;
    if (mc > 1e-12) {
        double q = (1 - mc * mc - r * r) / (2 * r * mc);
        if (q < -1) {                           /* outside the chart */
            v = cv_alloc(0);
            v.iscomplex = v.curve = 1;
            return v;
        }
        if (q < 1) {                            /* crosses the chart edge */
            double a = acos(q);
            t0 = ph + a;
            t1 = ph + 2 * M_PI - a;
        }
    } else if (r > 1) {                         /* encloses the chart */
        v = cv_alloc(0);
        v.iscomplex = v.curve = 1;
        return v;
    }
    v = cv_alloc(N + 1);
    for (i = 0; i <= N; i++) {
        double t = t0 + (t1 - t0) * i / N;
        v.re[i] = creal(c) + r * cos(t);
        v.im[i] = cimag(c) + r * sin(t);
    }
    v.iscomplex = v.curve = 1;
    return v;
}

/* stabin stabout gainin gainout gmax */
static CVec rf_circle(P *p, const char *fn, CVec *a, int na)
{
    int gain = !strncasecmp(fn, "gain", 4);
    int in = !strcasecmp(fn, "stabin") || !strcasecmp(fn, "gainin");
    int nfix = gain ? 2 : 1, pi, pj, k;
    double gdb = 0, f, den, r;
    double _Complex s[4], d, c;
    char m[128];
    CVec res;

    if (na != nfix && na != nfix + 2) {
        snprintf(m, sizeof m, "%s: use %s(%sf) or %s(%sf, i, j)", fn, fn,
                 gain ? "G, " : "", fn, gain ? "G, " : "");
        fail(p, m, NULL);
        goto out;
    }
    for (k = 0; k < nfix; k++)
        if (a[k].n != 1) {
            snprintf(m, sizeof m, "%s: the %s must be a number", fn,
                     gain && k == 0 ? "gain (dB)" : "frequency");
            fail(p, m, NULL);
            goto out;
        }
    if (gain) gdb = a[0].re[0];
    f = a[nfix - 1].re[0];
    if (!get_ports(p, fn, a + nfix, na - nfix, &pi, &pj) ||
        !s_at(p, fn, f, pi, pj, s)) goto out;
    /* s[0]=S11 s[1]=S12 s[2]=S21 s[3]=S22; "in" uses the source plane */
    d = s[0] * s[3] - s[1] * s[2];
    {
        double _Complex sa = in ? s[0] : s[3], sb = in ? s[3] : s[0];
        double p12 = cabs(s[1] * s[2]);
        if (!gain) {
            den = creal(sa * conj(sa)) - creal(d * conj(d));
            if (fabs(den) < 1e-12) {
                fail(p, "the stability circle is a straight line here", NULL);
                goto out;
            }
            c = conj(sa - d * conj(sb)) / den;
            r = p12 / fabs(den);
        } else {
            double g, K, rad;
            if (cabs(s[2]) == 0 || p12 == 0) {
                fail(p, "gain circles need S21 and S12 different from 0",
                     NULL);
                goto out;
            }
            g = pow(10, gdb / 10) / creal(s[2] * conj(s[2]));
            K = (1 - creal(s[0] * conj(s[0])) - creal(s[3] * conj(s[3])) +
                 creal(d * conj(d))) / (2 * p12);
            den = 1 + g * (creal(sa * conj(sa)) - creal(d * conj(d)));
            rad = 1 - 2 * K * p12 * g + p12 * p12 * g * g;
            /* stable device: G up to the maximum available gain (the
               radicand is positive again beyond, for circles that are
               not solutions) */
            if (rad < 0 || fabs(den) < 1e-12 ||
                (K > 1 && g > (K - sqrt(K * K - 1)) / p12 * (1 + 1e-9))) {
                char fs[32];
                fmt_eng(f, "Hz", fs, sizeof fs);
                snprintf(m, sizeof m, "%s: %.2f dB is above the maximum gain "
                         "at %s (see gmax())", fn, gdb, fs);
                fail(p, m, NULL);
                goto out;
            }
            c = g * conj(sa - d * conj(sb)) / den;
            r = sqrt(rad) / fabs(den);
        }
    }
    res = circle_arc(c, r);
    if (!gain) {
        /* the chart centre (a Z0 termination) gives |G_in| = |S11| on the
           load side, |G_out| = |S22| on the source side */
        int ctr_stable = cabs(in ? s[3] : s[0]) < 1;
        int ctr_inside = cabs(c) < r;
        int stable_inside = ctr_stable == ctr_inside;
        res.hatch = stable_inside ? -1 : 1;
        if (res.n == 0) res.chartstab = ctr_inside == stable_inside ? 1 : -1;
    }
    for (k = 0; k < na; k++) cvec_free(&a[k]);
    return res;
out:
    for (k = 0; k < na; k++) cvec_free(&a[k]);
    return cv_scalar(0, 0);
}

/* maximum available / stable gain in dB over the sweep */
static CVec gmax_vec(P *p, CVec *a, int na)
{
    int pi, pj, k, i, idx[4];
    CVec r;
    const Dataset *ds = p->ds;
    int ok = get_ports(p, "gmax", a, na, &pi, &pj);
    for (k = 0; k < na; k++) cvec_free(&a[k]);
    if (!ok) return cv_scalar(0, 0);
    if (!ds) { fail(p, "no simulation data", NULL); return cv_scalar(0, 0); }
    for (k = 0; k < 4; k++)
        if ((idx[k] = s_index(ds, k < 2 ? pi : pj,
                              k == 0 || k == 2 ? pi : pj)) < 0) {
            char m[96];
            snprintf(m, sizeof m, "gmax: no S-parameters between ports %d and "
                     "%d in this dataset", pi, pj);
            fail(p, m, NULL);
            return cv_scalar(0, 0);
        }
    r = cv_alloc(ds->npts);
    for (i = 0; i < ds->npts; i++) {
        double _Complex s[4], d;
        double p12, K, g;
        for (k = 0; k < 4; k++)
            s[k] = ds->re[idx[k]][i] + I * ds->im[idx[k]][i];
        d = s[0] * s[3] - s[1] * s[2];
        p12 = cabs(s[1] * s[2]);
        if (cabs(s[1]) == 0) { r.re[i] = HUGE_VAL; continue; }
        g = cabs(s[2]) / cabs(s[1]);                    /* MSG */
        K = p12 > 0 ? (1 - pow(cabs(s[0]), 2) - pow(cabs(s[3]), 2) +
                       pow(cabs(d), 2)) / (2 * p12) : HUGE_VAL;
        if (K > 1) g *= K - sqrt(K * K - 1);            /* MAG */
        r.re[i] = 10 * log10(g + 1e-300);
    }
    return r;
}

static CVec apply_func(P *p, const char *fn, CVec *a, int na)
{
    CVec x, r;
    int i;
    if (!strcasecmp(fn, "rollett") || !strcasecmp(fn, "rollet"))
        return rollett(p, a, na);
    if (!strcasecmp(fn, "gmax")) return gmax_vec(p, a, na);
    if (!strcasecmp(fn, "nfcirc")) return nfcirc(p, a, na);
    if (!strcasecmp(fn, "nf")) return nf_vec(p, a, na);
    if (!strcasecmp(fn, "stabin") || !strcasecmp(fn, "stabout") ||
        !strcasecmp(fn, "gainin") || !strcasecmp(fn, "gainout"))
        return rf_circle(p, fn, a, na);
    if (na < 1) { fail(p, "missing argument", fn); return cv_scalar(0, 0); }
    x = a[0];
    r = cv_alloc(x.n);

#define LOOP for (i = 0; i < x.n; i++)
    if (!strcasecmp(fn, "db")) {
        LOOP r.re[i] = 20.0 * log10(hypot(x.re[i], x.im[i]) + 1e-300);
    } else if (!strcasecmp(fn, "db10")) {
        LOOP r.re[i] = 10.0 * log10(hypot(x.re[i], x.im[i]) + 1e-300);
    } else if (!strcasecmp(fn, "dbm")) {
        /* peak voltage across R (default 50 Ohm) -> dBm */
        double R = na > 1 ? a[1].re[0] : 50.0;
        LOOP {
            double m = hypot(x.re[i], x.im[i]);
            r.re[i] = 10.0 * log10(m * m / (2.0 * R) / 1e-3 + 1e-300);
        }
    } else if (!strcasecmp(fn, "mag") || !strcasecmp(fn, "abs")) {
        LOOP r.re[i] = hypot(x.re[i], x.im[i]);
    } else if (!strcasecmp(fn, "phase") || !strcasecmp(fn, "ph")) {
        LOOP r.re[i] = atan2(x.im[i], x.re[i]) * 180.0 / M_PI;
    } else if (!strcasecmp(fn, "phaserad")) {
        LOOP r.re[i] = atan2(x.im[i], x.re[i]);
    } else if (!strcasecmp(fn, "unwrap")) {
        double prev = 0, off = 0;
        LOOP {
            double ph = atan2(x.im[i], x.re[i]) * 180.0 / M_PI;
            if (i > 0) {
                while (ph + off - prev > 180) off -= 360;
                while (ph + off - prev < -180) off += 360;
            }
            r.re[i] = ph + off;
            prev = r.re[i];
        }
    } else if (!strcasecmp(fn, "real") || !strcasecmp(fn, "re")) {
        LOOP r.re[i] = x.re[i];
    } else if (!strcasecmp(fn, "imag") || !strcasecmp(fn, "im")) {
        LOOP r.re[i] = x.im[i];
    } else if (!strcasecmp(fn, "conj")) {
        LOOP { r.re[i] = x.re[i]; r.im[i] = -x.im[i]; }
        r.iscomplex = 1;
    } else if (!strcasecmp(fn, "sqrt")) {
        LOOP {
            double m = sqrt(hypot(x.re[i], x.im[i]));
            double ph = atan2(x.im[i], x.re[i]) / 2;
            r.re[i] = m * cos(ph); r.im[i] = m * sin(ph);
        }
        r.iscomplex = x.iscomplex;
    } else if (!strcasecmp(fn, "exp")) {
        LOOP {
            double m = exp(x.re[i]);
            r.re[i] = m * cos(x.im[i]); r.im[i] = m * sin(x.im[i]);
        }
        r.iscomplex = x.iscomplex;
    } else if (!strcasecmp(fn, "ln") || !strcasecmp(fn, "log")) {
        LOOP {
            r.re[i] = log(hypot(x.re[i], x.im[i]));
            r.im[i] = atan2(x.im[i], x.re[i]);
        }
        r.iscomplex = x.iscomplex;
    } else if (!strcasecmp(fn, "log10")) {
        LOOP r.re[i] = log10(hypot(x.re[i], x.im[i]));
    } else if (!strcasecmp(fn, "sin")) {
        LOOP r.re[i] = sin(x.re[i]);
    } else if (!strcasecmp(fn, "cos")) {
        LOOP r.re[i] = cos(x.re[i]);
    } else if (!strcasecmp(fn, "tan")) {
        LOOP r.re[i] = tan(x.re[i]);
    } else if (!strcasecmp(fn, "vswr")) {
        LOOP {
            double m = hypot(x.re[i], x.im[i]);
            r.re[i] = m < 1 ? (1 + m) / (1 - m) : HUGE_VAL;
        }
    } else if (!strcasecmp(fn, "zin") || !strcasecmp(fn, "yin")) {
        double z0 = na > 1 ? a[1].re[0] : 50.0;
        int y = !strcasecmp(fn, "yin");
        LOOP {
            /* z = z0 (1+s)/(1-s) */
            double nr = 1 + x.re[i], ni = x.im[i];
            double dr = 1 - x.re[i], di = -x.im[i];
            double d, zr, zi;
            if (y) { double t; t = nr; nr = dr; dr = t; t = ni; ni = di; di = t; }
            d = dr * dr + di * di;
            zr = d ? (nr * dr + ni * di) / d : HUGE_VAL;
            zi = d ? (ni * dr - nr * di) / d : 0;
            r.re[i] = (y ? 1.0 / z0 : z0) * zr;
            r.im[i] = (y ? 1.0 / z0 : z0) * zi;
        }
        r.iscomplex = 1;
    } else if (!strcasecmp(fn, "gd") || !strcasecmp(fn, "deriv")) {
        CVec s = scale_vec(p);
        int gd = !strcasecmp(fn, "gd");
        double *ph = calloc(x.n ? x.n : 1, sizeof(double));
        double prev = 0, off = 0;
        LOOP {
            double v;
            if (gd) {
                v = atan2(x.im[i], x.re[i]);
                if (i > 0) {
                    while (v + off - prev > M_PI) off -= 2 * M_PI;
                    while (v + off - prev < -M_PI) off += 2 * M_PI;
                }
                v += off;
                prev = v;
            } else v = x.re[i];
            ph[i] = v;
        }
        if (s.n == x.n && x.n > 1) {
            LOOP {
                int i0 = i > 0 ? i - 1 : 0, i1 = i < x.n - 1 ? i + 1 : x.n - 1;
                double dx = s.re[i1] - s.re[i0];
                double dv = ph[i1] - ph[i0];
                r.re[i] = dx ? (gd ? -dv / (2 * M_PI * dx) : dv / dx) : 0;
            }
        }
        free(ph);
        cvec_free(&s);
    } else {
        fail(p, "unknown function", fn);
    }
#undef LOOP
    for (i = 0; i < na; i++) cvec_free(&a[i]);
    return r;
}

static int is_func(const char *n)
{
    static const char *f[] = { "db", "db10", "dbm", "mag", "abs", "phase",
        "ph", "phaserad", "unwrap", "real", "re", "imag", "im", "conj",
        "sqrt", "exp", "ln", "log", "log10", "sin", "cos", "tan", "vswr",
        "zin", "yin", "gd", "deriv", "rollett", "rollet", "gmax", "stabin", "stabout", "gainin", "gainout", "nfcirc", "nf",
        NULL };
    int i;
    for (i = 0; f[i]; i++)
        if (!strcasecmp(n, f[i])) return 1;
    return 0;
}

static CVec parse_prim(P *p)
{
    skipws(p);
    if (*p->s == '(') {
        CVec v;
        p->s++;
        v = parse_expr(p);
        skipws(p);
        if (*p->s == ')') p->s++;
        else fail(p, "missing ')'", NULL);
        return v;
    }
    if (isdigit((unsigned char)*p->s) || *p->s == '.') {
        char num[64];
        int i = 0;
        double d;
        while (i < 63 && (isalnum((unsigned char)*p->s) || *p->s == '.' ||
               ((*p->s == '+' || *p->s == '-') && i > 0 &&
                (num[i - 1] == 'e' || num[i - 1] == 'E'))))
            num[i++] = *p->s++;
        num[i] = 0;
        if (!parse_value(num, &d)) { fail(p, "bad number", num); d = 0; }
        return cv_scalar(d, 0);
    }
    if (isalpha((unsigned char)*p->s) || *p->s == '_') {
        char name[128];
        int i = 0;
        while (i < 127 && (isalnum((unsigned char)*p->s) || *p->s == '_' ||
               *p->s == '#' || *p->s == '.' || *p->s == ':'))
            name[i++] = *p->s++;
        name[i] = 0;
        skipws(p);
        if (*p->s == '(') {
            if (is_func(name)) {
                CVec args[4];
                int na = 0;
                p->s++;
                skipws(p);
                if (*p->s == ')') {             /* no argument: rollett() */
                    p->s++;
                    return apply_func(p, name, args, 0);
                }
                for (;;) {
                    if (na < 4) args[na++] = parse_expr(p);
                    else { CVec t = parse_expr(p); cvec_free(&t); }
                    skipws(p);
                    if (*p->s == ',') { p->s++; continue; }
                    break;
                }
                if (*p->s == ')') p->s++;
                else fail(p, "missing ')'", NULL);
                return apply_func(p, name, args, na);
            } else {
                /* raw vector name like v(out) i(v1) S(2,1) */
                char full[256], inner[128];
                int depth = 1, k = 0;
                p->s++;
                while (*p->s && depth) {
                    if (*p->s == '(') depth++;
                    if (*p->s == ')' && --depth == 0) break;
                    if (k < 127 && !isspace((unsigned char)*p->s))
                        inner[k++] = *p->s;
                    p->s++;
                }
                inner[k] = 0;
                if (*p->s == ')') p->s++;
                else fail(p, "missing ')'", NULL);
                if (strlen(name) == 1 && strchr("SsYyZz", name[0]) &&
                    strchr(inner, ',')) {
                    int a = 0, b = 0;
                    sscanf(inner, "%d,%d", &a, &b);
                    snprintf(full, sizeof full, "%c_%d_%d",
                             tolower((unsigned char)name[0]), a, b);
                    if (p->ds && dataset_var(p->ds, full) < 0)
                        snprintf(full, sizeof full, "v(%c_%d_%d)",
                                 tolower((unsigned char)name[0]), a, b);
                } else
                    snprintf(full, sizeof full, "%s(%s)", name, inner);
                return lookup_var(p, full);
            }
        }
        if (!strcasecmp(name, "pi")) return cv_scalar(M_PI, 0);
        if (!strcasecmp(name, "j")) return cv_scalar(0, 1);
        return lookup_var(p, name);
    }
    fail(p, "syntax error near", p->s);
    return cv_scalar(0, 0);
}

static CVec parse_unary(P *p);

static CVec parse_power(P *p)
{
    CVec a = parse_prim(p);
    skipws(p);
    if (*p->s == '^') {
        CVec b;
        p->s++;
        b = parse_unary(p);
        a = binop(p, a, b, '^');
    }
    return a;
}

static CVec parse_unary(P *p)
{
    skipws(p);
    if (*p->s == '-') {
        p->s++;
        return binop(p, cv_scalar(0, 0), parse_unary(p), '-');
    }
    if (*p->s == '+') { p->s++; return parse_unary(p); }
    return parse_power(p);
}

static CVec parse_term(P *p)
{
    CVec a = parse_unary(p);
    for (;;) {
        char op;
        skipws(p);
        op = *p->s;
        if (op != '*' && op != '/') break;
        p->s++;
        a = binop(p, a, parse_unary(p), op);
    }
    return a;
}

static CVec parse_expr(P *p)
{
    CVec a = parse_term(p);
    for (;;) {
        char op;
        skipws(p);
        op = *p->s;
        if (op != '+' && op != '-') break;
        p->s++;
        a = binop(p, a, parse_term(p), op);
    }
    return a;
}

int expr_eval(const char *s, const Dataset *ds, CVec *out,
              char *err, int errlen)
{
    P p;
    CVec v;
    p.s = s;
    p.ds = ds;
    p.err = err;
    p.errlen = errlen;
    p.failed = 0;
    err[0] = 0;
    v = parse_expr(&p);
    skipws(&p);
    if (*p.s && !p.failed) fail(&p, "unexpected text", p.s);
    if (p.failed) { cvec_free(&v); return 0; }
    *out = v;
    return 1;
}
