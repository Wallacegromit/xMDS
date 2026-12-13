/*
 * xMDS - monte.c : Monte Carlo (statistical) analysis
 *
 * A MONTE controller names up to 8 VAR entries with a tolerance and a
 * distribution, one per field:   name tol [gauss|unif]
 * where tol is relative ("5%") or absolute, with units ("20um", "0.1p").
 *
 *   unif  : uniform between nominal - tol and nominal + tol
 *   gauss : normal with sigma = tol/3, truncated at +- tol
 *
 * Run 0 is the nominal design; runs 1..N draw every variable at random
 * (independently; a variable used by several parts varies them all
 * together). For each run the VAR entries get the drawn values while
 * the netlist is written, then ngspice runs; the GUI runs several jobs
 * in parallel, each in its own directory <tmpdir>/mcJ.
 *
 * The datasets of the nominal run become the ordinary results; those
 * of runs 1..N hang on them (Dataset.mc), and the displays draw them as
 * thin lines behind the nominal trace. The GOALs of the page give the
 * yield: the fraction of the runs that meet every goal.
 *
 * xmds -monte design.dsn runs the same analysis without X and prints
 * the report.
 *
 * Parameter sweep: a PSWEEP controller names one VAR entry and its
 * values (lin / log from Start to Stop in Points values, or a list).
 * It uses the same machinery: run 0 is the design as it is, runs 1..N
 * the swept values; the datasets carry the values (Dataset.sweep*) and
 * the displays colour each run by its place in the sweep. The report
 * gives, for each value, the worst value of every GOAL.
 * xmds -sweep design.dsn prints it without X.
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "xmds.h"

#define MC_MAXVAR  8
#define MC_MAXRUN  1000
#define MC_MAXJOB  16
#define MC_MAXCTL  32

typedef struct {
    char   name[NAMELEN];
    double nom, tol;            /* tol: absolute                      */
    double tolin;               /* as given (fraction when rel)       */
    int    rel, unif;
} McVar;

typedef struct {
    Comp    *mc;
    int      sweep;             /* 1: parameter sweep (PSWEEP)        */
    char     how[64];           /* sweep: "lin 1p to 5p" ...          */
    char     how2[64];          /* second variable                    */
    int      n1, n2;            /* sweep: values of each variable     */
    int      nv, n, jobs;
    unsigned long seed;
    McVar    v[MC_MAXVAR];
    double  *val;               /* [(n + 1) * nv], run 0 nominal      */
    int      ng;
    OptGoal  g[MAXGOAL];
    int      nctl;
    char     ctl[MC_MAXCTL][NAMELEN];
    Dataset **res;              /* [(n + 1) * nctl]                   */
    char    *fail;              /* [n + 1] run failed                 */
} McSetup;

/* ================================================================== */
/* random numbers: xorshift64*, independent of the C library          */
/* ================================================================== */
static unsigned long long rng_s;

static void rng_seed(unsigned long s)
{
    rng_s = (unsigned long long)s * 0x9E3779B97F4A7C15ULL + 0x2545F4914F6CDD1DULL;
    if (!rng_s) rng_s = 1;
}

static double rng_unif(void)            /* (0, 1) */
{
    unsigned long long x = rng_s;
    x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
    rng_s = x;
    x *= 0x2545F4914F6CDD1DULL;
    return ((double)(x >> 11) + 0.5) / 9007199254740992.0;
}

static double rng_gauss(void)           /* N(0,1), Box-Muller */
{
    double u = rng_unif(), v = rng_unif();
    return sqrt(-2 * log(u)) * cos(2 * M_PI * v);
}

/* ================================================================== */
/* setup                                                              */
/* ================================================================== */
static char *var_entry(const char *name)
{
    Comp *c;
    int i;
    for (c = D->comps; c; c = c->next) {
        if (c->def->kind != CK_VAR) continue;
        for (i = 0; i < c->def->nparams; i++) {
            char n[NAMELEN], v[VALLEN];
            if (hier_split_assign(c->val[i], n, sizeof n, v, sizeof v) &&
                !strcasecmp(n, name))
                return c->val[i];
        }
    }
    return NULL;
}

static int num_or_expr(const char *s, double *v)
{
    while (isspace((unsigned char)*s)) s++;
    if (!*s) return 0;
    return parse_value(s, v) || hier_eval(s, v);
}

static void mc_free(McSetup *S)
{
    int i;
    if (S->res)
        for (i = 0; i < (S->n + 1) * S->nctl; i++)
            if (S->res[i]) dataset_free(S->res[i]);
    free(S->res);
    free(S->val);
    free(S->fail);
    memset(S, 0, sizeof *S);
}

/* the controller (MONTE or PSWEEP), the simulation controllers, the
   number of parallel jobs */
static int setup_common(McSetup *S, const char *cname, char *err, int errlen)
{
    Comp *c;
    int nmc = 0;
    char bad[NAMELEN] = "";
    const char *s;
    double d;
    for (c = D->comps; c; c = c->next) {
        if (c->def->kind == CK_OPTIM && !strcmp(c->def->name, cname)) {
            S->mc = c;
            nmc++;
        }
        if (comp_active_sim(c) && S->nctl < MC_MAXCTL)
            strlcpy0(S->ctl[S->nctl++], c->name, NAMELEN);
    }
    if (!nmc) {
        snprintf(err, errlen, "no %s controller on the page (insert one "
                 "from the Simulation palette)", cname);
        return 0;
    }
    if (nmc > 1) {
        snprintf(err, errlen, "only one %s controller is allowed", cname);
        return 0;
    }
    if (!S->nctl) {
        snprintf(err, errlen, "no simulation controller on the page");
        return 0;
    }
    if (!hier_scope_from_design(NULL, bad, sizeof bad)) {
        snprintf(err, errlen, "cannot evaluate variable %s", bad);
        return 0;
    }
    c = S->mc;
    s = comp_param(c, "Jobs");
    /* blank Jobs: the number of ngspice cores (XMDS_CORES / SET), else
       the number of processors of the machine */
    S->jobs = sim_cores() > 0 ? sim_cores() : (int)sysconf(_SC_NPROCESSORS_ONLN);
    if (*s) {
        if (!num_or_expr(s, &d) || d < 1) {
            snprintf(err, errlen, "%s: Jobs must be 1 or more", c->name);
            return 0;
        }
        S->jobs = (int)d;
    }
    if (S->jobs < 1) S->jobs = 1;
    if (S->jobs > MC_MAXJOB) S->jobs = MC_MAXJOB;
    S->ng = optim_page_goals(S->g, MAXGOAL);
    return 1;
}

/* the values of one swept variable: parameters Var<sfx>, Sweep<sfx>,
   Start<sfx>, Stop<sfx>, Points<sfx>, Values<sfx> of the PSWEEP.
   Returns the number of values (vals malloc'd), 0 if Var<sfx> is
   empty, -1 on an error */
static int sweep_values(Comp *c, const char *sfx, char *name, double *nom,
                        double **valsp, char *howtxt, int howlen,
                        char *err, int errlen)
{
    char how[16], pn[16], buf[VALLEN];
    double start = 0, stop = 0, d, *vals = NULL;
    int n = 0, i;
    const char *s;

#define PAR(x) (snprintf(pn, sizeof pn, "%s%s", x, sfx), comp_param(c, pn))
    name[0] = 0;
    if (sscanf(PAR("Var"), "%127s", buf) != 1) return 0;
    strlcpy0(name, buf, NAMELEN);
    if (!var_entry(name)) {
        snprintf(err, errlen, "%s: %s is not an entry of a VAR block",
                 c->name, name);
        return -1;
    }
    if (!hier_scope_get(name, nom)) {
        snprintf(err, errlen, "%s: cannot evaluate %s", c->name, name);
        return -1;
    }
    strlcpy0(how, PAR("Sweep"), sizeof how);
    if (!how[0]) strcpy(how, "lin");
    s = PAR("Values");
    if (*s && strcasecmp(how, "list")) strcpy(how, "list");
    if (!strcasecmp(how, "list")) {
        char *tok, *sp = NULL;
        strlcpy0(buf, s, sizeof buf);
        vals = calloc(MC_MAXRUN, sizeof(double));
        for (tok = strtok_r(buf, " ,;\t", &sp); tok;
             tok = strtok_r(NULL, " ,;\t", &sp)) {
            if (n >= MC_MAXRUN) break;
            if (!num_or_expr(tok, &vals[n])) {
                snprintf(err, errlen, "%s: Values%s: cannot read \"%s\"",
                         c->name, sfx, tok);
                free(vals);
                return -1;
            }
            n++;
        }
        if (!n) {
            snprintf(err, errlen, "%s: Sweep%s list needs Values%s "
                     "(\"1p 2.2p 4.7p\")", c->name, sfx, sfx);
            free(vals);
            return -1;
        }
        snprintf(howtxt, howlen, "list of %d values", n);
    } else if (!strcasecmp(how, "lin") || !strcasecmp(how, "log")) {
        int lg = !strcasecmp(how, "log");
        char a[24], b[24];
        if (!num_or_expr(PAR("Start"), &start) ||
            !num_or_expr(PAR("Stop"), &stop)) {
            snprintf(err, errlen, "%s: give Start%s and Stop%s", c->name,
                     sfx, sfx);
            return -1;
        }
        if (!num_or_expr(PAR("Points"), &d) || d < 1 || d > MC_MAXRUN ||
            d != floor(d)) {
            snprintf(err, errlen, "%s: Points%s must be a whole number from "
                     "1 to %d", c->name, sfx, MC_MAXRUN);
            return -1;
        }
        n = (int)d;
        if (lg && (start <= 0 || stop <= 0)) {
            snprintf(err, errlen, "%s: a log sweep needs Start%s and Stop%s "
                     "above 0", c->name, sfx, sfx);
            return -1;
        }
        vals = calloc(n, sizeof(double));
        for (i = 0; i < n; i++) {
            double t = n > 1 ? (double)i / (n - 1) : 0;
            vals[i] = lg ? start * pow(stop / start, t)
                         : start + (stop - start) * t;
        }
        fmt_eng(start, "", a, sizeof a);
        fmt_eng(stop, "", b, sizeof b);
        snprintf(howtxt, howlen, "%s %s to %s, %d values", lg ? "log" : "lin",
                 a, b, n);
    } else {
        snprintf(err, errlen, "%s: Sweep%s must be lin, log or list", c->name,
                 sfx);
        return -1;
    }
#undef PAR
    *valsp = vals;
    return n;
}

/* PSWEEP: one or two variables; the runs are every pair of values, the
   first variable changing fastest */
static int sweep_setup(McSetup *S, char *err, int errlen)
{
    Comp *c;
    double *v1 = NULL, *v2 = NULL;
    int n1, n2, i, j;

    memset(S, 0, sizeof *S);
    err[0] = 0;
    S->sweep = 1;
    if (!setup_common(S, "PSWEEP", err, errlen)) return 0;
    c = S->mc;
    n1 = sweep_values(c, "", S->v[0].name, &S->v[0].nom, &v1, S->how,
                      sizeof S->how, err, errlen);
    if (n1 == 0)
        snprintf(err, errlen, "%s: give the VAR entry to sweep (Var)",
                 c->name);
    if (n1 <= 0) return 0;
    n2 = sweep_values(c, "2", S->v[1].name, &S->v[1].nom, &v2, S->how2,
                      sizeof S->how2, err, errlen);
    if (n2 < 0) { free(v1); return 0; }
    if (n2 > 0 && !strcasecmp(S->v[0].name, S->v[1].name)) {
        snprintf(err, errlen, "%s: Var and Var2 are both %s", c->name,
                 S->v[0].name);
        free(v1); free(v2);
        return 0;
    }
    if (n2 == 0) { n2 = 1; S->nv = 1; }
    else S->nv = 2;
    if ((long)n1 * n2 > MC_MAXRUN) {
        snprintf(err, errlen, "%s: %d x %d = %d runs, at most %d", c->name,
                 n1, n2, n1 * n2, MC_MAXRUN);
        free(v1); free(v2);
        return 0;
    }
    S->n1 = n1;
    S->n2 = n2;
    S->n = n1 * n2;
    S->val = calloc((size_t)(S->n + 1) * S->nv, sizeof(double));
    S->res = calloc((size_t)(S->n + 1) * S->nctl, sizeof(Dataset *));
    S->fail = calloc((size_t)S->n + 1, 1);
    S->val[0] = S->v[0].nom;
    if (S->nv == 2) S->val[1] = S->v[1].nom;
    for (j = 0; j < n2; j++)
        for (i = 0; i < n1; i++) {
            int r = 1 + j * n1 + i;
            S->val[r * S->nv] = v1[i];
            if (S->nv == 2) S->val[r * S->nv + 1] = v2[j];
        }
    free(v1);
    free(v2);
    return 1;
}

static int mc_setup(McSetup *S, char *err, int errlen)
{
    Comp *c;
    int i, k;
    char dist[16];
    const char *s;
    double d;

    memset(S, 0, sizeof *S);
    err[0] = 0;
    if (!setup_common(S, "MONTE", err, errlen)) return 0;
    c = S->mc;
    if (!num_or_expr(comp_param(c, "N"), &d) || d < 1 || d > MC_MAXRUN ||
        d != floor(d)) {
        snprintf(err, errlen, "%s: N must be a whole number from 1 to %d",
                 c->name, MC_MAXRUN);
        return 0;
    }
    S->n = (int)d;
    s = comp_param(c, "Seed");
    S->seed = 1;
    if (*s) {
        if (!num_or_expr(s, &d) || d < 0) {
            snprintf(err, errlen, "%s: bad Seed", c->name);
            return 0;
        }
        S->seed = (unsigned long)d;
    }
    strlcpy0(dist, comp_param(c, "Dist"), sizeof dist);
    if (!dist[0]) strcpy(dist, "gauss");
    if (strcasecmp(dist, "gauss") && strcasecmp(dist, "unif")) {
        snprintf(err, errlen, "%s: Dist must be gauss or unif", c->name);
        return 0;
    }
    for (i = 1; i <= MC_MAXVAR; i++) {
        char pn[8], buf[VALLEN], name[VALLEN] = "", tol[64] = "", ds[16] = "";
        McVar *v = &S->v[S->nv];
        int nt;
        size_t L;
        snprintf(pn, sizeof pn, "Var%d", i);
        strlcpy0(buf, comp_param(c, pn), sizeof buf);
        nt = sscanf(buf, "%127s %63s %15s", name, tol, ds);
        if (nt <= 0) continue;
        if (nt < 2) {
            snprintf(err, errlen, "%s: %s: give a name and a tolerance "
                     "(\"W1 5%%\")", c->name, pn);
            return 0;
        }
        for (k = 0; k < S->nv; k++)
            if (!strcasecmp(S->v[k].name, name)) {
                snprintf(err, errlen, "%s: %s appears twice", c->name, name);
                return 0;
            }
        if (!var_entry(name)) {
            snprintf(err, errlen, "%s: %s is not an entry of a VAR block",
                     c->name, name);
            return 0;
        }
        strlcpy0(v->name, name, NAMELEN);
        if (!hier_scope_get(name, &v->nom)) {
            snprintf(err, errlen, "%s: cannot evaluate %s", c->name, name);
            return 0;
        }
        L = strlen(tol);
        if (L > 1 && tol[L - 1] == '%') {
            tol[L - 1] = 0;
            if (!num_or_expr(tol, &v->tolin) || v->tolin < 0) {
                snprintf(err, errlen, "%s: %s: bad tolerance", c->name, name);
                return 0;
            }
            v->tolin /= 100;
            v->rel = 1;
            v->tol = v->tolin * fabs(v->nom);
        } else {
            if (!num_or_expr(tol, &v->tol) || v->tol < 0) {
                snprintf(err, errlen, "%s: %s: bad tolerance", c->name, name);
                return 0;
            }
            v->tolin = v->tol;
        }
        if (!ds[0]) strlcpy0(ds, dist, sizeof ds);
        if (!strcasecmp(ds, "unif")) v->unif = 1;
        else if (strcasecmp(ds, "gauss")) {
            snprintf(err, errlen, "%s: %s: the distribution must be gauss "
                     "or unif", c->name, name);
            return 0;
        }
        S->nv++;
    }
    if (!S->nv) {
        snprintf(err, errlen, "%s: no variable to vary (Var1: \"name tol\")",
                 c->name);
        return 0;
    }
    /* the draws */
    S->val = calloc((size_t)(S->n + 1) * S->nv, sizeof(double));
    S->res = calloc((size_t)(S->n + 1) * S->nctl, sizeof(Dataset *));
    S->fail = calloc((size_t)S->n + 1, 1);
    rng_seed(S->seed);
    for (k = 0; k < S->nv; k++) S->val[k] = S->v[k].nom;
    for (i = 1; i <= S->n; i++)
        for (k = 0; k < S->nv; k++) {
            const McVar *v = &S->v[k];
            double z;
            if (v->unif) z = 2 * rng_unif() - 1;
            else
                do z = rng_gauss() / 3; while (fabs(z) > 1);
            S->val[i * S->nv + k] = v->nom + z * v->tol;
        }
    return 1;
}

/* write the values of run r into the VAR entries, keeping the old text */
static void vars_set(McSetup *S, int r, char saved[][VALLEN])
{
    int k;
    for (k = 0; k < S->nv; k++) {
        char *e = var_entry(S->v[k].name);
        if (!e) { saved[k][0] = 0; continue; }
        strlcpy0(saved[k], e, VALLEN);
        snprintf(e, VALLEN, "%s=%.10g", S->v[k].name, S->val[r * S->nv + k]);
    }
}

static void vars_restore(McSetup *S, char saved[][VALLEN])
{
    int k;
    for (k = 0; k < S->nv; k++) {
        char *e = var_entry(S->v[k].name);
        if (e && saved[k][0]) strlcpy0(e, saved[k], VALLEN);
    }
}

/* ================================================================== */
/* report                                                             */
/* ================================================================== */
typedef struct { char *s; size_t len, cap; } Str;

static void sadd(Str *b, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
static void sadd(Str *b, const char *fmt, ...)
{
    va_list ap;
    int n;
    for (;;) {
        va_start(ap, fmt);
        n = vsnprintf(b->s ? b->s + b->len : NULL,
                      b->s ? b->cap - b->len : 0, fmt, ap);
        va_end(ap);
        if (n < 0) return;
        if (b->s && b->len + (size_t)n < b->cap) { b->len += n; return; }
        b->cap = (b->cap + n + 1) * 2;
        b->s = realloc(b->s, b->cap);
    }
}

static void stats(const double *x, int n, double *mean, double *sd,
                  double *lo, double *hi)
{
    int i;
    double s = 0, q = 0;
    *lo = 1e300; *hi = -1e300;
    for (i = 0; i < n; i++) {
        s += x[i];
        if (x[i] < *lo) *lo = x[i];
        if (x[i] > *hi) *hi = x[i];
    }
    *mean = n ? s / n : 0;
    for (i = 0; i < n; i++) q += (x[i] - *mean) * (x[i] - *mean);
    *sd = n > 1 ? sqrt(q / (n - 1)) : 0;
    if (!n) *lo = *hi = 0;
}

static int ctl_index(const McSetup *S, const char *name)
{
    int c;
    for (c = 0; c < S->nctl; c++)
        if (!strcasecmp(S->ctl[c], name)) return c;
    return -1;
}

/* the goal's dataset in run r: its DS, or the first controller with
   results (as for the optimizer: the first simulated dataset) */
static const Dataset *goal_ds_run(const McSetup *S, const OptGoal *g, int r)
{
    int c;
    if (g->ds[0]) {
        c = ctl_index(S, g->ds);
        return c < 0 ? NULL : S->res[r * S->nctl + c];
    }
    for (c = 0; c < S->nctl; c++)
        if (S->res[c]) return S->res[r * S->nctl + c];
    return NULL;
}

/* evaluates the goals on every run: pass[r] = 1 met, 0 not, -1 failed
   run; returns the report text (malloc) */
static char *mc_report_build(McSetup *S, signed char *pass, int *yield,
                             int *nok)
{
    Str b = { 0 };
    int r, k, ok = 0, met = 0;
    double *x = malloc(sizeof(double) * (S->n + 1));
    double *worst = malloc(sizeof(double) * (S->n + 1) * (S->ng ? S->ng : 1));
    char *gfail = calloc((size_t)(S->n + 1) * (S->ng ? S->ng : 1), 1);
    char err[256];

    for (r = 1; r <= S->n; r++) {
        pass[r] = S->fail[r] ? -1 : 1;
        if (!S->fail[r]) ok++;
    }
    for (k = 0; k < S->ng; k++)
        for (r = 0; r <= S->n; r++) {
            const Dataset *ds;
            double c = 0, w = 0;
            if (S->fail[r]) continue;
            ds = goal_ds_run(S, &S->g[k], r);
            if (!ds || !optim_goal_eval(&S->g[k], ds, &c, &w, err, sizeof err)) {
                gfail[r * S->ng + k] = 2;           /* cannot evaluate */
                if (r) pass[r] = 0;
                continue;
            }
            worst[r * S->ng + k] = w;
            if (c > 0) {
                gfail[r * S->ng + k] = 1;
                if (r) pass[r] = 0;
            }
        }
    for (r = 1; r <= S->n; r++)
        if (pass[r] == 1) met++;

    sadd(&b, "MONTE CARLO ANALYSIS  (%s)\n\n", S->mc->name);
    sadd(&b, "%d random runs and the nominal design, seed %lu", S->n,
         S->seed);
    if (ok < S->n) sadd(&b, "; %d run(s) failed in ngspice", S->n - ok);
    sadd(&b, "\n\n");
    sadd(&b, "Variable    nominal    tol     dist   | drawn: mean  sigma"
         "      min        max\n");
    for (k = 0; k < S->nv; k++) {
        const McVar *v = &S->v[k];
        double m, sd, lo, hi;
        char tol[32];
        int n = 0;
        for (r = 1; r <= S->n; r++) x[n++] = S->val[r * S->nv + k];
        stats(x, n, &m, &sd, &lo, &hi);
        char e1[24], e2[24], e3[24], e4[24], e5[24];
        if (v->rel) snprintf(tol, sizeof tol, "%g%%", v->tolin * 100);
        else fmt_eng(v->tol, "", tol, sizeof tol);
        fmt_eng(v->nom, "", e1, sizeof e1);
        fmt_eng(m, "", e2, sizeof e2);
        fmt_eng(sd, "", e3, sizeof e3);
        fmt_eng(lo, "", e4, sizeof e4);
        fmt_eng(hi, "", e5, sizeof e5);
        sadd(&b, "%-10s  %-9s  %-6s  %-5s  | %-11s  %-9s  %-9s  %s\n",
             v->name, e1, tol, v->unif ? "unif" : "gauss", e2, e3, e4, e5);
    }
    if (S->ng) {
        sadd(&b, "\nGoal       condition                         met in\n");
        for (k = 0; k < S->ng; k++) {
            const OptGoal *g = &S->g[k];
            char cond[VALLEN + 40];
            double m, sd, lo, hi;
            int n = 0, gm = 0, bad = 0;
            for (r = 1; r <= S->n; r++) {
                if (S->fail[r]) continue;
                if (gfail[r * S->ng + k] == 2) { bad++; continue; }
                x[n++] = worst[r * S->ng + k];
                if (!gfail[r * S->ng + k]) gm++;
            }
            stats(x, n, &m, &sd, &lo, &hi);
            snprintf(cond, sizeof cond, "%s %c %g", g->expr, g->op, g->val);
            sadd(&b, "%-9s  %-32s  %5.1f %% of the runs\n", g->name, cond,
                 ok ? 100.0 * gm / ok : 0.0);
            sadd(&b, "           worst: nominal ");
            if (gfail[k] == 2) sadd(&b, "-");
            else sadd(&b, "%.4g", worst[k]);
            sadd(&b, ", mean %.4g, sigma %.3g, %.4g to %.4g\n", m, sd, lo, hi);
            if (bad)
                sadd(&b, "          (%d run(s) where the goal cannot be "
                     "evaluated)\n", bad);
        }
        sadd(&b, "\nYIELD: %d of %d runs meet every goal = %.1f %%\n", met, ok,
             ok ? 100.0 * met / ok : 0.0);
        sadd(&b, "(uncertainty of a yield Y from n runs: about "
             "sqrt(Y(1-Y)/n) = %.1f %% here)\n",
             ok ? 100 * sqrt((double)met / ok * (1 - (double)met / ok) / ok)
                : 0.0);
    } else
        sadd(&b, "\nNo GOAL on the page: add GOALs to get the yield.\n");
    free(x);
    free(worst);
    free(gfail);
    *yield = met;
    *nok = ok;
    return b.s;
}

/* parameter sweep: for each value, the worst value of every goal */
static char *sweep_report_build(McSetup *S, signed char *pass)
{
    Str b = { 0 };
    int r, k, nf = 0, nv = S->nv;
    char err[256], e[32];

    sadd(&b, "PARAMETER SWEEP  (%s)\n\n", S->mc->name);
    for (k = 0; k < nv; k++) {
        fmt_eng(S->val[k], "", e, sizeof e);
        sadd(&b, "%s swept: %s; in the design: %s\n", S->v[k].name,
             k ? S->how2 : S->how, e);
    }
    if (nv == 2) sadd(&b, "%d runs: every pair of values\n", S->n);
    for (r = 1; r <= S->n; r++) if (S->fail[r]) nf++;
    if (nf) sadd(&b, "%d run(s) failed in ngspice\n", nf);
    if (!S->ng)
        sadd(&b, "No GOAL on the page: add GOALs to get their values for "
             "each value.\n");
    sadd(&b, "\n  #");
    for (k = 0; k < nv; k++) sadd(&b, "  %-12s", S->v[k].name);
    for (k = 0; k < S->ng; k++) sadd(&b, "  %-14.14s", S->g[k].name);
    if (S->ng) sadd(&b, "  every goal");
    sadd(&b, "\n");
    for (r = 1; r <= S->n; r++) {
        int allok = 1;
        sadd(&b, "%3d", r);
        for (k = 0; k < nv; k++) {
            fmt_eng(S->val[r * nv + k], "", e, sizeof e);
            sadd(&b, "  %-12s", e);
        }
        pass[r] = 1;
        if (S->fail[r]) {
            sadd(&b, "  simulation failed\n");
            pass[r] = -1;
            continue;
        }
        for (k = 0; k < S->ng; k++) {
            const Dataset *ds = goal_ds_run(S, &S->g[k], r);
            double c = 0, w = 0;
            char cell[40];
            if (!ds || !optim_goal_eval(&S->g[k], ds, &c, &w, err, sizeof err)) {
                snprintf(cell, sizeof cell, "-");
                allok = 0;
            } else {
                snprintf(cell, sizeof cell, "%.4g %s", w, c > 0 ? "FAIL" : "ok");
                if (c > 0) allok = 0;
            }
            sadd(&b, "  %-14s", cell);
        }
        if (S->ng) sadd(&b, "  %s", allok ? "yes" : "no");
        sadd(&b, "\n");
        if (nv == 2 && r % S->n1 == 0 && r < S->n) sadd(&b, "\n");
    }
    if (S->ng) {
        sadd(&b, "\nGoals (worst value over each goal's range):\n");
        for (k = 0; k < S->ng; k++)
            sadd(&b, "  %-9s %s %c %g\n", S->g[k].name, S->g[k].expr,
                 S->g[k].op, S->g[k].val);
    }
    return b.s;
}

/* the nominal datasets become the results, the others hang on them */
static void mc_install(McSetup *S, signed char *pass)
{
    int c, r;
    sim_clear_results();
    for (c = 0; c < S->nctl; c++) {
        Dataset *nom = S->res[c];
        if (!nom) continue;
        nom->nmc = S->n;
        nom->mc = calloc(S->n, sizeof(Dataset *));
        nom->mcpass = calloc(S->n, 1);
        for (r = 1; r <= S->n; r++) {
            nom->mc[r - 1] = S->res[r * S->nctl + c];
            nom->mcpass[r - 1] = S->ng && !S->sweep ? pass[r] : 1;
            S->res[r * S->nctl + c] = NULL;
        }
        if (S->sweep) {
            nom->sweep = 1;
            nom->sweepn1 = S->n1;
            nom->sweepn2 = S->n2;
            strlcpy0(nom->sweepvar, S->v[0].name, NAMELEN);
            nom->sweepval = malloc(sizeof(double) * S->n);
            for (r = 0; r < S->n; r++)
                nom->sweepval[r] = S->val[(r + 1) * S->nv];
            if (S->nv == 2) {
                strlcpy0(nom->sweepvar2, S->v[1].name, NAMELEN);
                nom->sweepval2 = malloc(sizeof(double) * S->n);
                for (r = 0; r < S->n; r++)
                    nom->sweepval2[r] = S->val[(r + 1) * S->nv + 1];
            }
        }
        S->res[c] = NULL;
        dataset_append(nom);
    }
}

/* ================================================================== */
/* xmds -monte design.dsn                                             */
/* ================================================================== */
static void rm_dir(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (d) {
        while ((e = readdir(d))) {
            char p[1300];
            if (e->d_name[0] == '.') continue;
            snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
            unlink(p);
        }
        closedir(d);
    }
    rmdir(dir);
}

/* take the simulated datasets of the last batch run out of the list */
static void take_results(McSetup *S, int r)
{
    Dataset **pp = &datasets, *d;
    while ((d = *pp)) {
        int c = d->imported ? -1 : ctl_index(S, d->name);
        if (c >= 0 && !S->res[r * S->nctl + c]) {
            *pp = d->next;
            d->next = NULL;
            S->res[r * S->nctl + c] = d;
        } else
            pp = &d->next;
    }
}

int monte_main(int argc, char **argv)
{
    McSetup S;
    char err[300], dir[1200], saved[MC_MAXVAR][VALLEN];
    const char *t = getenv("TMPDIR"), *ng = getenv("XMDS_NGSPICE");
    signed char *pass;
    char *rep;
    int r, y, ok;

    int sweep = !strcmp(argv[1], "-sweep");
    if (argc != 3) {
        fprintf(stderr, "usage: xmds %s design.dsn\n", argv[1]);
        return 2;
    }
    complib_init();
    if (ng && *ng) sim_set_ngspice_path(ng);
    if (!design_load(argv[2])) {
        fprintf(stderr, "xmds: cannot load %s\n", argv[2]);
        return 1;
    }
    if (!(sweep ? sweep_setup(&S, err, sizeof err)
                : mc_setup(&S, err, sizeof err))) {
        fprintf(stderr, "xmds: %s\n", err);
        mc_free(&S);
        return 1;
    }
    snprintf(dir, sizeof dir, "%s/xmds-mc-XXXXXX", t && *t ? t : "/tmp");
    if (!mkdtemp(dir)) {
        fprintf(stderr, "xmds: cannot create %s\n", dir);
        return 1;
    }
    for (r = 0; r <= S.n; r++) {
        const char *rd = dir;
        char rundir[1300];
        if (sim_debug()) {          /* one directory per run, all kept */
            snprintf(rundir, sizeof rundir, "%s/%d", dir, r);
            if (mkdir(rundir, 0700) != 0 && errno != EEXIST) {
                fprintf(stderr, "xmds: cannot create %s\n", rundir);
                if (!sim_debug()) rm_dir(dir);
                return 1;
            }
            rd = rundir;
        }
        vars_set(&S, r, saved);
        ok = sim_run_batch(rd, err, sizeof err);
        vars_restore(&S, saved);
        take_results(&S, r);
        if (!ok) {
            S.fail[r] = 1;
            if (!r) {
                fprintf(stderr, "xmds: nominal run: %s\n", err);
                if (!sim_debug()) rm_dir(dir);
                else fprintf(stderr, "xmds: debug: intermediate files kept "
                             "in %s\n", dir);
                return 1;
            }
        }
    }
    if (sim_debug())
        fprintf(stderr, "xmds: debug: intermediate files kept in %s\n", dir);
    else
        rm_dir(dir);
    pass = calloc(S.n + 1, 1);
    rep = sweep ? sweep_report_build(&S, pass)
                : mc_report_build(&S, pass, &y, &ok);
    fputs(rep, stdout);
    free(rep);
    free(pass);
    mc_free(&S);
    return 0;
}

/* ================================================================== */
/* GUI: parallel jobs                                                 */
/* ================================================================== */
typedef struct {
    pid_t     pid;
    int       fd, run;
    XtInputId id;
    char      dir[1100];
} McJob;

static McSetup MS;
static McJob   job[MC_MAXJOB];
static int     mc_on, mc_next, mc_done, mc_stopping;
static Design *mc_D;
static char    mc_file[1024];
static char   *mc_rep;
static char    mc_err0[400];

int monte_running(void) { return mc_on; }
const char *monte_report(void) { return mc_rep ? mc_rep : ""; }
void monte_set_report(const char *s)
{
    free(mc_rep);
    mc_rep = s ? xstrdup(s) : NULL;
}

static void job_input(XtPointer cd, int *fd, XtInputId *id);

static void mc_finish(void)
{
    signed char *pass;
    int y = 0, ok = 0, j;
    if (!sim_debug())
        for (j = 0; j < MS.jobs; j++) rm_dir(job[j].dir);
    mc_on = 0;
    busy_cursor(0);
    if (mc_stopping || D != mc_D || strcmp(D->filename, mc_file)) {
        status("%s stopped", MS.sweep ? "parameter sweep" :
               "Monte Carlo analysis");
        mc_free(&MS);
        return;
    }
    if (MS.fail[0]) {
        char msg[600];
        snprintf(msg, sizeof msg, "%s: the design does not simulate:\n%s",
                 MS.sweep ? "Parameter sweep" : "Monte Carlo", mc_err0);
        status("%s failed", MS.sweep ? "parameter sweep" :
               "Monte Carlo analysis");
        mc_free(&MS);
        dlg_error(msg);
        return;
    }
    pass = calloc(MS.n + 1, 1);
    free(mc_rep);
    mc_rep = MS.sweep ? sweep_report_build(&MS, pass)
                      : mc_report_build(&MS, pass, &y, &ok);
    mc_install(&MS, pass);
    free(pass);
    results_save();
    if (MS.sweep) {
        int r, nf = 0;
        for (r = 1; r <= MS.n; r++) nf += MS.fail[r] != 0;
        if (MS.nv == 2)
            status("parameter sweep: %d x %d values of %s and %s done%s",
                   MS.n1, MS.n2, MS.v[0].name, MS.v[1].name,
                   nf ? " (some failed: see the report)" : "");
        else
            status("parameter sweep: %d values of %s done%s", MS.n,
                   MS.v[0].name, nf ? " (some failed: see the report)" : "");
        mc_free(&MS);
        textwin_show("mc", "PARAMETER SWEEP", mc_rep);
        plots_redraw_all();
        schem_redraw();
        return;
    }
    if (MS.ng)
        status("Monte Carlo: %d runs, yield %.1f %% (%d of %d meet every "
               "goal)", MS.n, ok ? 100.0 * y / ok : 0.0, y, ok);
    else
        status("Monte Carlo: %d runs done (no GOAL, no yield)", MS.n);
    mc_free(&MS);
    textwin_show("mc", "MONTE CARLO", mc_rep);
    plots_redraw_all();
    schem_redraw();
}

/* starts the next run in job j; returns 0 when there is none left */
static int job_start(int j)
{
    McJob *J = &job[j];
    char err[256], fn[1200], saved[MC_MAXVAR][VALLEN];
    char *net;
    FILE *f;
    int pfd[2], c;

    while (!mc_stopping && mc_next <= MS.n) {
        int r = mc_next++;
        if (sim_debug()) {
            /* one directory per run: no run overwrites another */
            snprintf(J->dir, sizeof J->dir, "%s/mc%d", sim_tmpdir(), r);
            if (mkdir(J->dir, 0700) != 0 && errno != EEXIST) {
                MS.fail[r] = 1;
                mc_done++;
                continue;
            }
        }
        vars_set(&MS, r, saved);
        net = netlist_generate(J->dir, err, sizeof err);
        vars_restore(&MS, saved);
        snprintf(fn, sizeof fn, "%s/netlist.cir", J->dir);
        if (err[0] || !(f = fopen(fn, "w"))) {
            free(net);
            MS.fail[r] = 1;
            if (!r) snprintf(mc_err0, sizeof mc_err0, "%s",
                             err[0] ? err : "cannot write the netlist");
            mc_done++;
            continue;
        }
        fputs(net, f);
        fclose(f);
        free(net);
        for (c = 0; c < MS.nctl; c++) {
            snprintf(fn, sizeof fn, "%s/%s.raw", J->dir, MS.ctl[c]);
            unlink(fn);
        }
        if (pipe(pfd) < 0) { MS.fail[r] = 1; mc_done++; continue; }
        J->pid = fork();
        if (J->pid < 0) {
            close(pfd[0]); close(pfd[1]);
            MS.fail[r] = 1; mc_done++;
            continue;
        }
        if (J->pid == 0) {
            int fd = open("/dev/null", O_RDONLY);
            if (fd >= 0) { dup2(fd, 0); close(fd); }
            snprintf(fn, sizeof fn, "%s/ngspice.log", J->dir);
            fd = open(fn, O_WRONLY | O_CREAT | O_TRUNC, 0644);
            if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
            close(pfd[0]);      /* pfd[1] stays open until ngspice exits */
            if (chdir(J->dir) != 0) _exit(126);
            execlp(sim_ngspice_path(), sim_ngspice_path(), "-b",
                   "netlist.cir", (char *)NULL);
            _exit(127);
        }
        close(pfd[1]);
        J->fd = pfd[0];
        J->run = r;
        J->id = XtAppAddInput(app, J->fd, (XtPointer)XtInputReadMask,
                              job_input, (XtPointer)(long)j);
        return 1;
    }
    J->pid = 0;
    return 0;
}

static int jobs_busy(void)
{
    int j, n = 0;
    for (j = 0; j < MS.jobs; j++) if (job[j].pid > 0) n++;
    return n;
}

static void job_input(XtPointer cd, int *fd, XtInputId *id)
{
    int j = (int)(long)cd, st = 0, c, r;
    McJob *J = &job[j];
    char buf[256];
    ssize_t n = read(*fd, buf, sizeof buf);
    XtInputId myid = *id;
    if (n > 0) return;
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
    XtRemoveInput(myid);
    close(J->fd);
    J->fd = -1;
    while (waitpid(J->pid, &st, 0) < 0 && errno == EINTR)
        ;
    J->pid = 0;
    r = J->run;
    if (!mc_stopping) {
        for (c = 0; c < MS.nctl; c++) {
            char fn[1200];
            Dataset *ds;
            snprintf(fn, sizeof fn, "%s/%s.raw", J->dir, MS.ctl[c]);
            ds = sim_raw_read(fn, MS.ctl[c]);
            if (ds) MS.res[r * MS.nctl + c] = ds;
            else MS.fail[r] = 1;
        }
        if (MS.fail[r] && !r) {
            if (WIFEXITED(st) && WEXITSTATUS(st) == 127)
                snprintf(mc_err0, sizeof mc_err0, "could not execute %s",
                         sim_ngspice_path());
            else
                snprintf(mc_err0, sizeof mc_err0, "ngspice failed, see "
                         "WINDOW > Simulation Log (F5)");
        }
    }
    mc_done++;
    if (!mc_stopping)
        status("%s: %d of %d runs done ... (PERFORM > Stop %s)",
               MS.sweep ? "Parameter sweep" : "Monte Carlo", mc_done,
               MS.n + 1, MS.sweep ? "Parameter Sweep" : "Monte Carlo");
    job_start(j);
    if (!jobs_busy()) mc_finish();
}

static void analysis_start(int sweep)
{
    char err[300];
    int j;

    if (mc_on) {
        status("a %s is already running", MS.sweep ? "parameter sweep" :
               "Monte Carlo analysis");
        return;
    }
    if (sim_running() || optim_running()) {
        status("wait for the simulation or the optimization to end");
        return;
    }
    if (!(sweep ? sweep_setup(&MS, err, sizeof err)
                : mc_setup(&MS, err, sizeof err))) {
        mc_free(&MS);
        dlg_error(err);
        return;
    }
    if (MS.jobs > MS.n + 1) MS.jobs = MS.n + 1;
    results_mark();
    mc_on = 1;
    mc_next = 0;
    mc_done = 0;
    mc_stopping = 0;
    mc_err0[0] = 0;
    mc_D = D;
    strlcpy0(mc_file, D->filename, sizeof mc_file);
    for (j = 0; j < MS.jobs; j++) {
        job[j].dir[0] = 0;
        /* debug mode: job_start() makes one directory per run */
        if (!sim_debug()) {
            snprintf(job[j].dir, sizeof job[j].dir, "%s/mc%d", sim_tmpdir(), j);
            mkdir(job[j].dir, 0700);
        }
        job[j].pid = 0;
        job[j].fd = -1;
    }
    busy_cursor(1);
    status("%s: %d runs, %d in parallel ...", sweep ? "Parameter sweep" :
           "Monte Carlo", MS.n + 1, MS.jobs);
    for (j = 0; j < MS.jobs; j++) job_start(j);
    if (!jobs_busy()) mc_finish();
}

void monte_start(void) { analysis_start(0); }
void sweep_start(void) { analysis_start(1); }

void monte_stop(void)
{
    int j;
    if (!mc_on) { status("no Monte Carlo analysis or sweep running"); return; }
    mc_stopping = 1;
    for (j = 0; j < MS.jobs; j++)
        if (job[j].pid > 0) kill(job[j].pid, SIGTERM);
    status("stopping the %s ...", MS.sweep ? "parameter sweep" :
           "Monte Carlo analysis");
}

/* at exit: kill the jobs, remove their directories */
void monte_cleanup(void)
{
    int j;
    if (!mc_on) return;
    for (j = 0; j < MS.jobs; j++) {
        if (job[j].pid > 0) {
            kill(job[j].pid, SIGKILL);
            waitpid(job[j].pid, NULL, 0);
        }
        if (!sim_debug()) rm_dir(job[j].dir);
    }
    mc_on = 0;
}
