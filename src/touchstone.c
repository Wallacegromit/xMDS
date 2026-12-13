/*
 * xMDS - touchstone.c : import of Touchstone (.s1p .s2p ... .sNp) files
 *
 * Supported: Touchstone 1.x and the common subset of 2.0
 *   option line   # <Hz|kHz|MHz|GHz|THz> <S|Y|Z> <RI|MA|DB> R <z0>
 *   2.0 keywords  [Version] [Number of Ports] [Two-Port Data Order]
 *                 [Number of Frequencies] [Reference] [Matrix Format]
 *                 [Network Data] [Noise Data] [End]
 *   data order    1.x two-port: S11 S21 S12 S22, N>2: row by row
 *   noise block   of 2-port files (1.x: after the network data, 2.0:
 *                 [Noise Data]): freq NFmin(dB) |Gopt| ang(Gopt) Rn,
 *                 Rn normalised to R in 1.x, in Ohms in 2.0; it gives
 *                 the vectors nfmin (dB), gopt and rn (Ohms) on the
 *                 frequencies of the network data (interpolated,
 *                 NaN outside the noise data)
 * Export (touchstone_write): S-parameters of a dataset as .sNp, MA/DB/RI.
 * Y and Z data are kept (y_i_j / z_i_j, in Siemens / Ohms) and also
 * converted to S parameters (s_i_j) with the reference impedance.
 * The result is a Dataset with "frequency" and complex s_i_j vectors,
 * exactly like the output of an ngspice SP analysis.
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>
#include <limits.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include "xmds.h"

#define MAXPORTS 32

typedef struct { double re, im; } Cx;

static Cx cx(double r, double i) { Cx c; c.re = r; c.im = i; return c; }
static Cx cmul(Cx a, Cx b) { return cx(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re); }

/* in-place inverse of an n x n complex matrix (Gauss-Jordan) */
static int cinv(Cx *a, int n)
{
    Cx *b = calloc((size_t)n * n, sizeof(Cx));
    int i, j, k;
    for (i = 0; i < n; i++) b[i * n + i] = cx(1, 0);
    for (k = 0; k < n; k++) {
        int p = k;
        double best = hypot(a[k * n + k].re, a[k * n + k].im);
        Cx piv, inv;
        double d;
        for (i = k + 1; i < n; i++) {
            double m = hypot(a[i * n + k].re, a[i * n + k].im);
            if (m > best) { best = m; p = i; }
        }
        if (best < 1e-300) { free(b); return 0; }
        if (p != k)
            for (j = 0; j < n; j++) {
                Cx t = a[k * n + j]; a[k * n + j] = a[p * n + j]; a[p * n + j] = t;
                t = b[k * n + j]; b[k * n + j] = b[p * n + j]; b[p * n + j] = t;
            }
        piv = a[k * n + k];
        d = piv.re * piv.re + piv.im * piv.im;
        inv = cx(piv.re / d, -piv.im / d);
        for (j = 0; j < n; j++) {
            a[k * n + j] = cmul(a[k * n + j], inv);
            b[k * n + j] = cmul(b[k * n + j], inv);
        }
        for (i = 0; i < n; i++) {
            Cx f;
            if (i == k) continue;
            f = a[i * n + k];
            if (f.re == 0 && f.im == 0) continue;
            for (j = 0; j < n; j++) {
                Cx t = cmul(f, a[k * n + j]);
                a[i * n + j].re -= t.re; a[i * n + j].im -= t.im;
                t = cmul(f, b[k * n + j]);
                b[i * n + j].re -= t.re; b[i * n + j].im -= t.im;
            }
        }
    }
    memcpy(a, b, (size_t)n * n * sizeof(Cx));
    free(b);
    return 1;
}

/* S = (A - I)(A + I)^-1 with A = Z/z0, or S = (I - A)(I + A)^-1 with A = Y z0 */
static int to_s(const Cx *m, Cx *s, int n, int isy)
{
    Cx *num = calloc((size_t)n * n, sizeof(Cx));
    Cx *den = calloc((size_t)n * n, sizeof(Cx));
    int i, j, k, ok;
    for (i = 0; i < n; i++)
        for (j = 0; j < n; j++) {
            Cx a = m[i * n + j], e = cx(i == j, 0);
            if (isy) {
                num[i * n + j] = cx(e.re - a.re, -a.im);
                den[i * n + j] = cx(e.re + a.re, a.im);
            } else {
                num[i * n + j] = cx(a.re - e.re, a.im);
                den[i * n + j] = cx(a.re + e.re, a.im);
            }
        }
    ok = cinv(den, n);
    if (ok)
        for (i = 0; i < n; i++)
            for (j = 0; j < n; j++) {
                Cx acc = cx(0, 0);
                for (k = 0; k < n; k++) {
                    Cx t = cmul(num[i * n + k], den[k * n + j]);
                    acc.re += t.re; acc.im += t.im;
                }
                s[i * n + j] = acc;
            }
    free(num);
    free(den);
    return ok;
}

static void strip_comment(char *l)
{
    char *p = strchr(l, '!');
    if (p) *p = 0;
}

static int ports_from_name(const char *fname)
{
    const char *dot = strrchr(fname, '.');
    int n = 0;
    if (!dot || (dot[1] != 's' && dot[1] != 'S')) return 0;
    if (sscanf(dot + 2, "%d", &n) != 1) return 0;
    {
        const char *p = dot + 2;
        while (isdigit((unsigned char)*p)) p++;
        if (*p != 'p' && *p != 'P') return 0;
    }
    return n;
}

static int kw_is(const char *line, const char *kw)
{
    return !strncasecmp(line, kw, strlen(kw));
}

/* S with port reference impedances ref[] -> S with a common z0:
   Z = F (I-S)^-1 (I+S) F with F = diag(sqrt(ref)), then S' from Z/z0 */
static int renorm(const Cx *s, Cx *out, int n, const double *ref, double z0)
{
    Cx *a = calloc((size_t)n * n, sizeof(Cx));
    Cx *z = calloc((size_t)n * n, sizeof(Cx));
    int i, j, k, ok;
    for (i = 0; i < n; i++)
        for (j = 0; j < n; j++) {
            Cx v = s[i * n + j];
            a[i * n + j] = cx((i == j) - v.re, -v.im);      /* I - S */
        }
    ok = cinv(a, n);
    if (ok) {
        for (i = 0; i < n; i++)
            for (j = 0; j < n; j++) {
                Cx acc = cx(0, 0);
                double f = sqrt(ref[i] * ref[j]) / z0;
                for (k = 0; k < n; k++) {
                    Cx b = s[k * n + j], t;
                    b.re += (k == j);                         /* I + S */
                    t = cmul(a[i * n + k], b);
                    acc.re += t.re; acc.im += t.im;
                }
                z[i * n + j] = cx(acc.re * f, acc.im * f);
            }
        ok = to_s(z, out, n, 0);
    }
    free(a);
    free(z);
    return ok;
}

/* the vectors nfmin, gopt, rn from the noise rows nb (5 numbers each),
   interpolated on the network frequencies */
static void add_noise(Dataset *ds, const double *nb, int nrow, double fmul,
                      double rscale)
{
    int k = ds->nvars, p, r, v;
    static const char *names[3] = { "nfmin", "gopt", "rn" };
    double f0, f1;
    /* rows in increasing frequency only */
    for (r = 1; r < nrow; r++)
        if (nb[5 * r] <= nb[5 * (r - 1)]) { nrow = r; break; }
    f0 = nb[0] * fmul;
    f1 = nb[5 * (nrow - 1)] * fmul;
    ds->nvars += 3;
    ds->vname = realloc(ds->vname, ds->nvars * sizeof(char *));
    ds->re = realloc(ds->re, ds->nvars * sizeof(double *));
    ds->im = realloc(ds->im, ds->nvars * sizeof(double *));
    for (v = 0; v < 3; v++) {
        ds->vname[k + v] = xstrdup(names[v]);
        ds->re[k + v] = calloc(ds->npts, sizeof(double));
        ds->im[k + v] = calloc(ds->npts, sizeof(double));
    }
    for (p = 0; p < ds->npts; p++) {
        double f = ds->re[0][p], t, nf, gr, gi, rn;
        const double *a, *b;
        if (f < f0 * (1 - 1e-9) || f > f1 * (1 + 1e-9)) {
            for (v = 0; v < 3; v++) ds->re[k + v][p] = NAN;
            ds->im[k + 1][p] = NAN;
            continue;
        }
        for (r = 0; r < nrow - 2 && f > nb[5 * (r + 1)] * fmul; r++) ;
        a = nb + 5 * r;
        b = nrow > 1 ? a + 5 : a;
        t = b[0] != a[0] ? (f - a[0] * fmul) / ((b[0] - a[0]) * fmul) : 0;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        nf = a[1] + t * (b[1] - a[1]);
        gr = (1 - t) * a[2] * cos(a[3] * M_PI / 180) + t * b[2] * cos(b[3] * M_PI / 180);
        gi = (1 - t) * a[2] * sin(a[3] * M_PI / 180) + t * b[2] * sin(b[3] * M_PI / 180);
        rn = (a[4] + t * (b[4] - a[4])) * rscale;
        ds->re[k][p] = nf;
        ds->re[k + 1][p] = gr;
        ds->im[k + 1][p] = gi;
        ds->re[k + 2][p] = rn;
    }
}

/* parse the file; returns a dataset (not appended) or NULL */
Dataset *touchstone_read(const char *fname, char *err, int errlen)
{
    FILE *f = fopen(fname, "r");
    char line[4096];
    double fmul = 1e9, z0 = 50.0;
    char ptype = 'S', fmt[4] = "MA";
    int have_option = 0, version2 = 0, nports, order21 = 1, in_data = 1;
    int in_noise = 0;
    double *nz = NULL;              /* 2.0 [Noise Data] numbers */
    size_t nnz = 0, capnz = 0;
    int matrix_full = 1;
    double ref[MAXPORTS];
    int nref = 0, ref_pending = 0, mixed = 0;
    double *num = NULL;
    size_t nnum = 0, cap = 0;
    int per, npts, i, j, p;
    Dataset *ds;

    err[0] = 0;
    if (!f) { snprintf(err, errlen, "cannot open file"); return NULL; }
    nports = ports_from_name(fname);

    while (fgets(line, sizeof line, f)) {
        char *s = line, *e;
        strip_comment(s);
        while (isspace((unsigned char)*s)) s++;
        if (!*s) continue;
        if (*s == '[') {
            if (kw_is(s, "[Version]")) version2 = atof(s + 9) >= 2.0;
            else if (kw_is(s, "[Number of Ports]")) nports = atoi(s + 17);
            else if (kw_is(s, "[Two-Port Data Order]"))
                order21 = strstr(s, "21_12") != NULL;
            else if (kw_is(s, "[Reference]")) {
                /* one value per port, possibly over several lines */
                char *q = s + 11;
                double r;
                nref = 0;
                while (nref < MAXPORTS && (r = strtod(q, &e), e != q)) {
                    ref[nref++] = r;
                    q = e;
                }
                ref_pending = nports > 0 && nref < nports;
                if (nref && ref[0] > 0) z0 = ref[0];
            } else if (kw_is(s, "[Matrix Format]"))
                matrix_full = strstr(s, "Full") || strstr(s, "full") ||
                              strstr(s, "FULL");
            else if (kw_is(s, "[Network Data]")) { in_data = 1; in_noise = 0; }
            else if (kw_is(s, "[Noise Data]")) { in_data = 0; in_noise = 1; }
            else if (kw_is(s, "[End]")) in_data = in_noise = 0;
            continue;
        }
        if (ref_pending && (isdigit((unsigned char)*s) || *s == '.')) {
            /* continuation of [Reference] */
            double r;
            char *q = s;
            while (nref < MAXPORTS && nref < nports &&
                   (r = strtod(q, &e), e != q)) {
                ref[nref++] = r;
                q = e;
            }
            ref_pending = nref < nports;
            continue;
        }
        if (*s == '#') {
            char tok[64];
            int off = 0, n;
            if (have_option) continue;    /* only the first one counts */
            have_option = 1;
            s++;
            while (sscanf(s + off, "%63s%n", tok, &n) == 1) {
                off += n;
                if (!strcasecmp(tok, "Hz")) fmul = 1;
                else if (!strcasecmp(tok, "kHz")) fmul = 1e3;
                else if (!strcasecmp(tok, "MHz")) fmul = 1e6;
                else if (!strcasecmp(tok, "GHz")) fmul = 1e9;
                else if (!strcasecmp(tok, "THz")) fmul = 1e12;
                else if (!strcasecmp(tok, "S") || !strcasecmp(tok, "Y") ||
                         !strcasecmp(tok, "Z") || !strcasecmp(tok, "H") ||
                         !strcasecmp(tok, "G"))
                    ptype = (char)toupper((unsigned char)tok[0]);
                else if (!strcasecmp(tok, "RI") || !strcasecmp(tok, "MA") ||
                         !strcasecmp(tok, "DB")) {
                    fmt[0] = (char)toupper((unsigned char)tok[0]);
                    fmt[1] = (char)toupper((unsigned char)tok[1]);
                } else if (!strcasecmp(tok, "R")) {
                    double r;
                    if (sscanf(s + off, "%lf%n", &r, &n) == 1) { z0 = r; off += n; }
                }
            }
            continue;
        }
        if (in_noise) {
            for (;;) {
                double v = strtod(s, &e);
                if (e == s) break;
                if (nnz == capnz) {
                    capnz = capnz ? capnz * 2 : 256;
                    nz = realloc(nz, capnz * sizeof(double));
                }
                nz[nnz++] = v;
                s = e;
            }
            continue;
        }
        if (!in_data) continue;
        for (;;) {
            double v = strtod(s, &e);
            if (e == s) break;
            if (nnum == cap) {
                cap = cap ? cap * 2 : 4096;
                num = realloc(num, cap * sizeof(double));
            }
            num[nnum++] = v;
            s = e;
        }
    }
    fclose(f);

    if (nports < 1 || nports > MAXPORTS) {
        snprintf(err, errlen, "cannot determine the number of ports "
                 "(expected a .sNp file name or [Number of Ports])");
        free(num);
        free(nz);
        return NULL;
    }
    if (ptype == 'H' || ptype == 'G') {
        snprintf(err, errlen, "%c-parameter files are not supported", ptype);
        free(num);
        free(nz);
        return NULL;
    }
    if (!matrix_full) {
        snprintf(err, errlen, "only [Matrix Format] Full is supported");
        free(num);
        free(nz);
        return NULL;
    }
    per = 1 + 2 * nports * nports;
    /* count network points: stop at a non increasing frequency (noise) */
    npts = 0;
    {
        double prev = -1;
        size_t k;
        for (k = 0; k + per <= nnum; k += per) {
            if (num[k] <= prev) break;
            prev = num[k];
            npts++;
        }
    }
    if (npts == 0) {
        snprintf(err, errlen, "no network data found");
        free(num);
        free(nz);
        return NULL;
    }

    ds = calloc(1, sizeof *ds);
    ds->imported = 1;
    ds->nports = nports;
    ds->z0 = z0;
    ds->complex = 1;
    ds->npts = npts;
    strcpy(ds->analysis, "sp");
    snprintf(ds->plotname, sizeof ds->plotname, "Touchstone %c (%d port)",
             ptype, nports);
    strlcpy0(ds->source, fname, sizeof ds->source);
    ds->nvars = 1 + nports * nports * (ptype == 'S' ? 1 : 2);
    ds->vname = calloc(ds->nvars, sizeof(char *));
    ds->re = calloc(ds->nvars, sizeof(double *));
    ds->im = calloc(ds->nvars, sizeof(double *));
    for (i = 0; i < ds->nvars; i++) {
        ds->re[i] = calloc(npts, sizeof(double));
        ds->im[i] = calloc(npts, sizeof(double));
    }
    ds->vname[0] = xstrdup("frequency");
    for (i = 0; i < nports; i++)
        for (j = 0; j < nports; j++) {
            char nm[32];
            int k = 1 + i * nports + j;
            snprintf(nm, sizeof nm, "s_%d_%d", i + 1, j + 1);
            ds->vname[k] = xstrdup(nm);
            if (ptype != 'S') {
                snprintf(nm, sizeof nm, "%c_%d_%d",
                         tolower((unsigned char)ptype), i + 1, j + 1);
                ds->vname[k + nports * nports] = xstrdup(nm);
            }
        }

    /* different reference impedances per port: S is renormalised to
       the first one, so the dataset has a single z0 */
    if (nref >= nports && nports <= MAXPORTS)
        for (i = 1; i < nports; i++)
            if (fabs(ref[i] - ref[0]) > 1e-9 * fabs(ref[0]) && ref[i] > 0)
                mixed = 1;
    {
        Cx *m = calloc((size_t)nports * nports, sizeof(Cx));
        Cx *sm = calloc((size_t)nports * nports, sizeof(Cx));
        int bad = 0;
        for (p = 0; p < npts; p++) {
            const double *row = num + (size_t)p * per;
            ds->re[0][p] = row[0] * fmul;
            for (i = 0; i < nports * nports; i++) {
                double a = row[1 + 2 * i], b = row[2 + 2 * i];
                int r = i / nports, c = i % nports;
                Cx v;
                if (fmt[0] == 'R') v = cx(a, b);
                else {
                    double mag = fmt[0] == 'D' ? pow(10, a / 20) : a;
                    v = cx(mag * cos(b * M_PI / 180), mag * sin(b * M_PI / 180));
                }
                /* 2-port: S11 S21 S12 S22 unless [Two-Port Data Order] 12_21 */
                if (nports == 2 && order21) { int t = r; r = c; c = t; }
                m[r * nports + c] = v;
            }
            if (ptype == 'S' && mixed) {
                if (!renorm(m, sm, nports, ref, z0)) bad++;
                memcpy(m, sm, (size_t)nports * nports * sizeof(Cx));
            }
            if (ptype == 'S') {
                for (i = 0; i < nports * nports; i++) {
                    ds->re[1 + i][p] = m[i].re;
                    ds->im[1 + i][p] = m[i].im;
                }
            } else {
                /* 1.x: Y/Z normalised to z0, 2.0: absolute units */
                double scale = version2 ? 1.0 : (ptype == 'Z' ? z0 : 1.0 / z0);
                for (i = 0; i < nports * nports; i++) {
                    Cx a = cx(m[i].re * scale, m[i].im * scale);
                    ds->re[1 + nports * nports + i][p] = a.re;
                    ds->im[1 + nports * nports + i][p] = a.im;
                    /* normalised matrix for the S conversion */
                    m[i] = ptype == 'Z' ? cx(a.re / z0, a.im / z0)
                                        : cx(a.re * z0, a.im * z0);
                }
                if (!to_s(m, sm, nports, ptype == 'Y')) bad++;
                for (i = 0; i < nports * nports; i++) {
                    ds->re[1 + i][p] = sm[i].re;
                    ds->im[1 + i][p] = sm[i].im;
                }
            }
        }
        free(m);
        free(sm);
        if (bad) snprintf(err, errlen, "warning: %d singular points in "
                          "%c to S conversion", bad, ptype);
    }
    /* noise parameters (2-port): 1.x after the network data */
    if (nports == 2) {
        const double *nb = nz;
        size_t nn = nnz;
        double rscale = version2 ? 1.0 : z0;
        if (!nn) {
            nb = num + (size_t)npts * per;
            nn = nnum - (size_t)npts * per;
            rscale = z0;
        }
        if (nn >= 5) add_noise(ds, nb, (int)(nn / 5), fmul, rscale);
    }
    free(num);
    free(nz);
    return ds;
}

/* ------------------------------------------------------------------ */
static void make_name(const char *fname, char *out, int outlen)
{
    const char *b = strrchr(fname, '/');
    char *p, *dot;
    b = b ? b + 1 : fname;
    strlcpy0(out, b, outlen);
    dot = strrchr(out, '.');
    if (dot && dot != out) *dot = 0;
    for (p = out; *p; p++)
        if (!isalnum((unsigned char)*p) && *p != '_') *p = '_';
    if (!isalpha((unsigned char)out[0])) {
        char tmp[NAMELEN + 2];
        snprintf(tmp, sizeof tmp, "D%.*s", NAMELEN - 2, out);
        strlcpy0(out, tmp, outlen);
    }
}

/* import a file as a dataset; re-importing the same name replaces it */
Dataset *data_import_touchstone(const char *fname, char *err, int errlen)
{
    Dataset *ds = touchstone_read(fname, err, errlen), *old;
    char nm[NAMELEN];
    Comp *c;
    if (!ds) return NULL;
    make_name(fname, nm, sizeof nm);
    /* avoid clashes with simulation controller names */
    for (c = D->comps; c; c = c->next)
        if (c->def->kind == CK_SIM && !strcasecmp(c->name, nm)) {
            strncat(nm, "_DATA", sizeof nm - strlen(nm) - 1);
            break;
        }
    old = dataset_find(nm);
    if (old && !old->imported) {
        strncat(nm, "_DATA", sizeof nm - strlen(nm) - 1);
        old = dataset_find(nm);
    }
    if (old) dataset_remove(old);
    strlcpy0(ds->name, nm, NAMELEN);
    {
        char full[PATH_MAX];
        if (realpath(fname, full)) strlcpy0(ds->source, full, sizeof ds->source);
    }
    dataset_append(ds);
    return ds;
}

/* find a data file named in a design: absolute, relative to the design
   directory, relative to the current directory, or (moved) the same
   base name next to the design.  Returns 1 and the path if found. */
int datafile_resolve(const char *fn, char *out, int outlen)
{
    const char *b = strrchr(fn, '/');
    const char *dslash = strrchr(D->filename, '/');
    int dl = dslash ? (int)(dslash - D->filename) : 0;
    struct stat st;
    b = b ? b + 1 : fn;
    if (!*fn) return 0;
    if (fn[0] != '/' && dslash) {
        snprintf(out, outlen, "%.*s/%s", dl, D->filename, fn);
        if (stat(out, &st) == 0) return 1;
    }
    snprintf(out, outlen, "%s", fn);
    if (stat(out, &st) == 0) return 1;
    if (dslash) snprintf(out, outlen, "%.*s/%s", dl, D->filename, b);
    else snprintf(out, outlen, "%s", b);
    if (stat(out, &st) == 0) return 1;
    snprintf(out, outlen, "%s", fn);
    return 0;
}

/* re-import the DATAFILE entries read from a design file; entries
   that cannot be loaded stay in D->datafile and are saved again */
void data_load_pending(void)
{
    int i, nfail = 0;
    char msg[1024] = "";
    for (i = 0; i < D->ndatafile; i++) {
        char path[2100], err[256];
        const char *fn = path;
        datafile_resolve(D->datafile[i], path, sizeof path);
        if (!data_import_touchstone(fn, err, sizeof err)) {
            if (nfail != i)
                memmove(D->datafile[nfail], D->datafile[i], sizeof D->datafile[0]);
            nfail++;
            if (strlen(msg) < 700)
                snprintf(msg + strlen(msg), sizeof msg - strlen(msg),
                         "%s: %s\n", D->datafile[nfail - 1], err);
        } else if (!strncmp(err, "warning", 7)) {
            if (strlen(msg) < 700)
                snprintf(msg + strlen(msg), sizeof msg - strlen(msg),
                         "%s: %s\n", D->datafile[i], err);
        }
    }
    D->ndatafile = nfail;
    if (msg[0]) dlg_error(msg);
}

/* xmds -dump file.sNp : print the parsed data (for checking) */
int touchstone_dump(const char *fname)
{
    char err[256];
    Dataset *ds = touchstone_read(fname, err, sizeof err);
    int p, k;
    if (!ds) { fprintf(stderr, "xmds: %s: %s\n", fname, err); return 1; }
    if (err[0]) fprintf(stderr, "xmds: %s\n", err);
    printf("# %s: %d port(s), %d points, z0=%g\n# frequency", ds->plotname,
           ds->nports, ds->npts, ds->z0);
    for (k = 1; k < ds->nvars; k++)
        printf(" re(%s) im(%s)", ds->vname[k], ds->vname[k]);
    printf("\n");
    for (p = 0; p < ds->npts; p++) {
        printf("%.10g", ds->re[0][p]);
        for (k = 1; k < ds->nvars; k++)
            printf(" %.8g %.8g", ds->re[k][p], ds->im[k][p]);
        printf("\n");
    }
    dataset_free(ds);
    return 0;
}

/* ================================================================== */
/* export                                                             */
/* ================================================================== */
/* number of ports of an S-parameter dataset (0 if it has none) */
int touchstone_nports(const Dataset *ds)
{
    int n = 0, i, a, b;
    char c;
    if (!ds || ds->npts < 1) return 0;
    for (i = 1; i < ds->nvars; i++) {
        const char *v = ds->vname[i];
        if (!strncasecmp(v, "v(", 2)) v += 2;
        if (sscanf(v, "s_%d_%d%c", &a, &b, &c) >= 2 && a == b && a > n)
            n = a;
    }
    for (a = 1; a <= n; a++)            /* every s_i_j must be there */
        for (b = 1; b <= n; b++) {
            char nm[32], nm2[40];
            snprintf(nm, sizeof nm, "s_%d_%d", a, b);
            snprintf(nm2, sizeof nm2, "v(%s)", nm);
            if (dataset_var(ds, nm) < 0 && dataset_var(ds, nm2) < 0)
                return 0;
        }
    return n > MAXPORTS ? 0 : n;
}

static int svar(const Dataset *ds, int a, int b)
{
    char nm[32], nm2[40];
    int k;
    snprintf(nm, sizeof nm, "s_%d_%d", a, b);
    k = dataset_var(ds, nm);
    if (k < 0) {
        snprintf(nm2, sizeof nm2, "v(%s)", nm);
        k = dataset_var(ds, nm2);
    }
    return k;
}

/* reference impedance of each port: the file's for imported data, the
   Z of the PORT parts of the design for simulated data */
static void port_refs(const Dataset *ds, int n, double *z)
{
    Comp *c;
    int i;
    for (i = 0; i < n; i++) z[i] = ds->imported && ds->z0 > 0 ? ds->z0 : 50;
    if (ds->imported) return;
    hier_scope_from_design(NULL, NULL, 0);
    for (c = D->comps; c; c = c->next) {
        double v, num;
        if (c->def->kind != CK_PORT) continue;
        if (!parse_value(comp_param(c, "Num"), &num)) continue;
        i = (int)num - 1;
        if (i < 0 || i >= n) continue;
        if ((parse_value(comp_param(c, "Z"), &v) ||
             hier_eval(comp_param(c, "Z"), &v)) && v > 0)
            z[i] = v;
    }
}

static const char *fmt_names[] = { "MA", "DB", "RI" };
static const char *unit_names[] = { "Hz", "kHz", "MHz", "GHz" };
static const double unit_div[] = { 1, 1e3, 1e6, 1e9 };

static void put_pair(FILE *f, double re, double im, int fmt)
{
    if (fmt == TS_RI)
        fprintf(f, " %15.9g %15.9g", re, im);
    else {
        double m = hypot(re, im), ph = atan2(im, re) * 180.0 / M_PI;
        if (fmt == TS_DB) fprintf(f, " %15.9g %11.6f", 20.0 * log10(m + 1e-300), ph);
        else fprintf(f, " %15.9g %11.6f", m, ph);
    }
}

/* write the S-parameters of ds as a Touchstone file: version 1.1 when
   all ports have the same reference impedance, 2.0 with [Reference]
   otherwise.  Returns the number of ports, 0 on error (err set). */
int touchstone_write(const Dataset *ds, const char *fname, int fmt, int unit,
                     char *err, int errlen)
{
    double z[MAXPORTS];
    int n = touchstone_nports(ds), same = 1, i, a, b, p;
    int k[MAXPORTS][MAXPORTS];
    FILE *f;
    time_t now = time(NULL);
    char date[64];

    err[0] = 0;
    if (!n) {
        snprintf(err, errlen, "%s has no S-parameters (use an SP analysis "
                 "or imported Touchstone data)", ds ? ds->name : "dataset");
        return 0;
    }
    if (fmt < 0 || fmt > 2) fmt = TS_MA;
    if (unit < 0 || unit > 3) unit = 3;
    port_refs(ds, n, z);
    for (i = 1; i < n; i++)
        if (fabs(z[i] - z[0]) > 1e-12 * fabs(z[0])) same = 0;
    for (a = 0; a < n; a++)
        for (b = 0; b < n; b++) k[a][b] = svar(ds, a + 1, b + 1);
    f = fopen(fname, "w");
    if (!f) { snprintf(err, errlen, "cannot write %s", fname); return 0; }
    strftime(date, sizeof date, "%Y-%m-%d %H:%M", localtime(&now));
    fprintf(f, "! %d-port S-parameters written by xMDS %s, %s\n", n,
            XMDS_VERSION, date);
    fprintf(f, "! design  : %s\n", D->filename[0] ? D->filename : "(not saved)");
    fprintf(f, "! dataset : %s%s%s\n", ds->name,
            ds->imported ? ", imported from " : "",
            ds->imported ? ds->source : "");
    if (!same) {
        fprintf(f, "[Version] 2.0\n");
        fprintf(f, "# %s S %s R %g\n", unit_names[unit], fmt_names[fmt], z[0]);
        fprintf(f, "[Number of Ports] %d\n", n);
        if (n == 2) fprintf(f, "[Two-Port Data Order] 21_12\n");
        fprintf(f, "[Number of Frequencies] %d\n", ds->npts);
        fprintf(f, "[Reference]");
        for (i = 0; i < n; i++) fprintf(f, " %g", z[i]);
        fprintf(f, "\n[Network Data]\n");
    } else
        fprintf(f, "# %s S %s R %g\n", unit_names[unit], fmt_names[fmt], z[0]);
    if (n == 2)
        fprintf(f, "! freq       S11 %s        S21 %s        S12 %s        S22 %s\n",
                fmt_names[fmt], fmt_names[fmt], fmt_names[fmt], fmt_names[fmt]);
    for (p = 0; p < ds->npts; p++) {
        fprintf(f, "%-15.10g", ds->re[0][p] / unit_div[unit]);
        if (n <= 2) {
            /* 1 port: S11; 2 ports: S11 S21 S12 S22 */
            for (b = 0; b < n; b++)
                for (a = 0; a < n; a++)
                    put_pair(f, ds->re[k[a][b]][p], ds->im[k[a][b]][p], fmt);
            fputc('\n', f);
        } else {
            /* row by row, at most 4 pairs per line, each row on new lines */
            for (a = 0; a < n; a++) {
                if (a) fprintf(f, "%-15s", "");
                for (b = 0; b < n; b++) {
                    if (b && b % 4 == 0) fprintf(f, "\n%-15s", "");
                    put_pair(f, ds->re[k[a][b]][p], ds->im[k[a][b]][p], fmt);
                }
                fputc('\n', f);
            }
        }
    }
    if (!same) fprintf(f, "[End]\n");
    if (fclose(f) != 0) {
        snprintf(err, errlen, "error while writing %s", fname);
        return 0;
    }
    return n;
}

/* xmds -touchstone design.dsn out.sNp [dataset] [MA|DB|RI] [Hz|kHz|MHz|GHz]:
   simulate the design (no X) and write one dataset */
int touchstone_export_main(int argc, char **argv)
{
    char err[300], dir[1200];
    const char *t = getenv("TMPDIR"), *ng = getenv("XMDS_NGSPICE");
    const char *dsname = NULL;
    Dataset *ds = NULL;
    int i, fmt = TS_MA, unit = 3, n;

    if (argc < 4) {
        fprintf(stderr, "usage: xmds -touchstone design.dsn out.sNp "
                "[dataset] [MA|DB|RI] [Hz|kHz|MHz|GHz]\n");
        return 2;
    }
    for (i = 4; i < argc; i++) {
        int j, done = 0;
        for (j = 0; j < 3; j++)
            if (!strcasecmp(argv[i], fmt_names[j])) { fmt = j; done = 1; }
        for (j = 0; j < 4; j++)
            if (!strcasecmp(argv[i], unit_names[j])) { unit = j; done = 1; }
        if (!done) dsname = argv[i];
    }
    complib_init();
    if (ng && *ng) sim_set_ngspice_path(ng);
    if (!design_load(argv[2])) {
        fprintf(stderr, "xmds: cannot load %s\n", argv[2]);
        return 1;
    }
    for (i = 0; i < D->ndatafile; i++) {     /* imported data files */
        char path[2100];
        datafile_resolve(D->datafile[i], path, sizeof path);
        if (!data_import_touchstone(path, err, sizeof err))
            fprintf(stderr, "xmds: %s: %s\n", D->datafile[i], err);
    }
    snprintf(dir, sizeof dir, "%s/xmds-ts-XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(dir)) { fprintf(stderr, "xmds: cannot create %s\n", dir); return 1; }
    n = sim_run_batch(dir, err, sizeof err);
    if (sim_debug())
        fprintf(stderr, "xmds: debug: intermediate files kept in %s\n", dir);
    else {
        char cmd[1300];
        snprintf(cmd, sizeof cmd, "rm -rf '%s'", dir);
        if (system(cmd) != 0) { /* nothing */ }
    }
    if (!n) { fprintf(stderr, "xmds: %s\n", err); return 1; }
    if (dsname) {
        ds = dataset_find(dsname);
        if (!ds) { fprintf(stderr, "xmds: no dataset %s\n", dsname); return 1; }
    } else
        for (ds = datasets; ds && !touchstone_nports(ds); ds = ds->next)
            ;
    if (!ds) { fprintf(stderr, "xmds: no S-parameter dataset\n"); return 1; }
    n = touchstone_write(ds, argv[3], fmt, unit, err, sizeof err);
    if (!n) { fprintf(stderr, "xmds: %s\n", err); return 1; }
    fprintf(stderr, "xmds: %s: %d-port, %d points from %s\n", argv[3], n,
            ds->npts, ds->name);
    return 0;
}
