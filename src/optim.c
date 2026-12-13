/*
 * xMDS - optim.c : circuit optimization with ASCO
 *
 *   The page holds one OPTIM controller, which names the variables to
 *   vary (entries of the VAR blocks, with their range), and GOAL parts,
 *   which put limits on trace expressions over an x range.
 *
 *   ASCO (a differential evolution optimizer, followed by a local
 *   search) runs in "general" mode in <tmpdir>/opt:
 *
 *     opt.txt     variable template, "W=#W#" lines (line 1 is a title)
 *     opt.cfg     algorithm settings, parameters and measurements
 *     extract/    one file per measurement: where to find its value
 *     general.sh  run by ASCO for every evaluation; it calls
 *                   xmds -opteval design.dsn <original path> <host>.txt
 *     design.dsn  a copy of the design as it was when started
 *
 *   xmds -opteval sets the variables, writes the netlist, runs ngspice,
 *   evaluates the goals and prints
 *
 *     COST = <sum over goals of Weight * mean(violation^2)>
 *     GOAL1 = <worst value of the expression in the range>
 *     ...
 *
 *   COST is the single objective ASCO minimizes (MIN); the goals are
 *   only monitored (MON), so the ASCO log shows them.  COST is 0 when
 *   every goal is met.
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>
#include <unistd.h>
#include <limits.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include "xmds.h"

#define MAXOPTVAR  8
#define BADCOST    1e30

typedef struct {
    char   name[NAMELEN];
    double lo, hi, init;
    int    islog;
    char   orig[VALLEN];        /* value text in the VAR block */
} OptVar;


typedef struct {
    Comp   *opt;
    int     nv, ng;
    OptVar  v[MAXOPTVAR];
    OptGoal g[MAXGOAL];
    int     iter, np, method, seed;
    double  F, CR, costvar;
    double  cost0;              /* cost of the starting point */
} OptSetup;

/* ================================================================== */
/* setup from the page                                                */
/* ================================================================== */
static int num_or_expr(const char *s, double *v)
{
    while (isspace((unsigned char)*s)) s++;
    if (!*s) return 0;
    return parse_value(s, v) || hier_eval(s, v);
}

/* the VAR entry "name=value" of the design; NULL if none */
static char *var_entry(const char *name, Comp **owner)
{
    Comp *c;
    int i;
    for (c = D->comps; c; c = c->next) {
        if (c->def->kind != CK_VAR) continue;
        for (i = 0; i < c->def->nparams; i++) {
            char n[NAMELEN], v[VALLEN];
            if (!hier_split_assign(c->val[i], n, sizeof n, v, sizeof v))
                continue;
            if (!strcasecmp(n, name)) {
                if (owner) *owner = c;
                return c->val[i];
            }
        }
    }
    return NULL;
}

static int parse_op(const char *s, int *op)
{
    while (isspace((unsigned char)*s)) s++;
    if (!strcmp(s, "<") || !strcmp(s, "<=") || !strcasecmp(s, "LE") ||
        !strcasecmp(s, "LT")) *op = '<';
    else if (!strcmp(s, ">") || !strcmp(s, ">=") || !strcasecmp(s, "GE") ||
             !strcasecmp(s, "GT")) *op = '>';
    else if (!strcmp(s, "=") || !strcmp(s, "==") || !strcasecmp(s, "EQ"))
        *op = '=';
    else return 0;
    return 1;
}

/* one GOAL part -> OptGoal; the VAR scope must be set */
static int goal_parse(const Comp *c, OptGoal *g, char *err, int errlen)
{
    const char *s;
    memset(g, 0, sizeof *g);
    strlcpy0(g->name, c->name, NAMELEN);
    strlcpy0(g->expr, comp_param(c, "Expr"), VALLEN);
    strlcpy0(g->ds, comp_param(c, "DS"), NAMELEN);
    if (!g->expr[0]) {
        snprintf(err, errlen, "%s: Expr is empty", c->name);
        return 0;
    }
    if (!parse_op(comp_param(c, "Op"), &g->op)) {
        snprintf(err, errlen, "%s: Op must be <, > or =", c->name);
        return 0;
    }
    if (!num_or_expr(comp_param(c, "Value"), &g->val)) {
        snprintf(err, errlen, "%s: bad Value", c->name);
        return 0;
    }
    s = comp_param(c, "Start");
    if (*s) {
        if (!num_or_expr(s, &g->x0)) {
            snprintf(err, errlen, "%s: bad Start", c->name);
            return 0;
        }
        g->has0 = 1;
    }
    s = comp_param(c, "Stop");
    if (*s) {
        if (!num_or_expr(s, &g->x1)) {
            snprintf(err, errlen, "%s: bad Stop", c->name);
            return 0;
        }
        g->has1 = 1;
    }
    if (g->has0 && g->has1 && g->x1 < g->x0) {
        double t = g->x0; g->x0 = g->x1; g->x1 = t;
    }
    s = comp_param(c, "Weight");
    g->w = 1;
    if (*s && (!num_or_expr(s, &g->w) || g->w < 0)) {
        snprintf(err, errlen, "%s: Weight must be a number >= 0",
                 c->name);
        return 0;
    }
    return 1;
}

static int optim_setup(OptSetup *S, char *err, int errlen)
{
    Comp *c;
    int i, nopt = 0;
    char bad[NAMELEN] = "";

    memset(S, 0, sizeof *S);
    err[0] = 0;
    hier_scope_from_design(NULL, bad, sizeof bad);
    for (c = D->comps; c; c = c->next) {
        if (c->def->kind != CK_OPTIM) continue;
        if (!strcmp(c->def->name, "OPTIM")) { S->opt = c; nopt++; continue; }
        if (strcmp(c->def->name, "GOAL")) continue;      /* MONTE */
        /* GOAL */
        if (S->ng >= MAXGOAL) {
            snprintf(err, errlen, "too many goals (at most %d)", MAXGOAL);
            return 0;
        }
        if (!goal_parse(c, &S->g[S->ng], err, errlen)) return 0;
        S->ng++;
    }
    if (!nopt) {
        snprintf(err, errlen, "no OPTIM controller on the page (insert one "
                 "from the Simulation palette)");
        return 0;
    }
    if (nopt > 1) {
        snprintf(err, errlen, "only one OPTIM controller is allowed");
        return 0;
    }
    if (!S->ng) {
        snprintf(err, errlen, "no GOAL on the page (insert one from the "
                 "Simulation palette)");
        return 0;
    }
    c = S->opt;
    for (i = 1; i <= MAXOPTVAR; i++) {
        char pn[8], buf[VALLEN], name[VALLEN], lo[64], hi[64], sc[16] = "";
        const char *s;
        char *e;
        OptVar *v = &S->v[S->nv];
        int k, n;
        snprintf(pn, sizeof pn, "Var%d", i);
        strlcpy0(buf, comp_param(c, pn), sizeof buf);
        for (e = buf; *e; e++) if (*e == ',' || *e == ';') *e = ' ';
        n = sscanf(buf, "%127s %63s %63s %15s", name, lo, hi, sc);
        if (n <= 0) continue;
        if (n < 3) {
            snprintf(err, errlen, "%s %s: write  name min max [log]",
                     c->name, pn);
            return 0;
        }
        if (strlen(name) >= NAMELEN) {
            snprintf(err, errlen, "%s %s: name too long", c->name, pn);
            return 0;
        }
        for (k = 0; k < S->nv; k++)
            if (!strcasecmp(S->v[k].name, name)) {
                snprintf(err, errlen, "%s: variable %s named twice",
                         c->name, name);
                return 0;
            }
        strlcpy0(v->name, name, NAMELEN);
        if (!num_or_expr(lo, &v->lo) || !num_or_expr(hi, &v->hi)) {
            snprintf(err, errlen, "%s %s: bad min or max", c->name, pn);
            return 0;
        }
        if (v->hi < v->lo) { double t = v->lo; v->lo = v->hi; v->hi = t; }
        if (!(v->hi > v->lo)) {
            snprintf(err, errlen, "%s %s: max must be above min", c->name, pn);
            return 0;
        }
        if (n == 4) {
            if (!strcasecmp(sc, "log")) v->islog = 1;
            else if (strcasecmp(sc, "lin")) {
                snprintf(err, errlen, "%s %s: scale must be lin or log",
                         c->name, pn);
                return 0;
            }
        }
        if (v->islog && v->lo <= 0) {
            snprintf(err, errlen, "%s %s: log scale needs min > 0",
                     c->name, pn);
            return 0;
        }
        s = var_entry(name, NULL);
        if (!s) {
            snprintf(err, errlen, "%s: %s is not a variable of a VAR block",
                     c->name, name);
            return 0;
        }
        {
            char nn[NAMELEN];
            hier_split_assign(s, nn, sizeof nn, v->orig, sizeof v->orig);
        }
        if (!hier_scope_get(name, &v->init)) {
            snprintf(err, errlen, "variable %s has no value", name);
            return 0;
        }
        if (v->init < v->lo) v->init = v->lo;
        if (v->init > v->hi) v->init = v->hi;
        S->nv++;
    }
    if (!S->nv) {
        snprintf(err, errlen, "%s: no variable to optimize (Var1: "
                 "name min max)", c->name);
        return 0;
    }
    {
        double d;
        S->iter = 50;
        if (num_or_expr(comp_param(c, "Iter"), &d) && d >= 1) S->iter = (int)d;
        S->np = 10 * S->nv;
        if (S->np < 10) S->np = 10;
        if (num_or_expr(comp_param(c, "NP"), &d) && d >= 4) S->np = (int)d;
        S->method = 3;
        if (num_or_expr(comp_param(c, "Method"), &d) && d >= 1 && d <= 10)
            S->method = (int)d;
        S->F = 0.85;
        if (num_or_expr(comp_param(c, "F"), &d) && d > 0 && d <= 2) S->F = d;
        S->CR = 1;
        if (num_or_expr(comp_param(c, "CR"), &d) && d >= 0 && d <= 1) S->CR = d;
        S->seed = 3;
        if (num_or_expr(comp_param(c, "Seed"), &d)) S->seed = (int)d;
        S->costvar = 1e-6;
        if (num_or_expr(comp_param(c, "CostVar"), &d) && d > 0) S->costvar = d;
    }
    return 1;
}

/* the GOALs of the page, for the displays (goals with an error are
   left out); returns their number */
int optim_page_goals(OptGoal *g, int max)
{
    Comp *c;
    int n = 0;
    char err[128];
    if (!D) return 0;
    hier_scope_from_design(NULL, NULL, 0);
    for (c = D->comps; c && n < max; c = c->next)
        if (c->def->kind == CK_OPTIM && !strcmp(c->def->name, "GOAL") &&
            goal_parse(c, &g[n], err, sizeof err))
            n++;
    return n;
}

/* ================================================================== */
/* goal evaluation                                                    */
/* ================================================================== */
static const Dataset *goal_dataset(const OptGoal *g)
{
    const Dataset *d;
    if (g->ds[0]) return dataset_find(g->ds);
    for (d = datasets; d; d = d->next)
        if (!d->imported) return d;
    return NULL;
}

/* Weight * mean square violation; *worst = the value furthest on the
   wrong side (or the closest to the limit when the goal is met) */
static int goal_error(const OptGoal *g, double *cost, double *worst,
                      char *err, int errlen)
{
    const Dataset *ds = goal_dataset(g);
    if (!ds) {
        snprintf(err, errlen, "%s: no dataset %s", g->name,
                 g->ds[0] ? g->ds : "(no simulation results)");
        return 0;
    }
    return optim_goal_eval(g, ds, cost, worst, err, errlen);
}

/* the same on a given dataset (also used by the Monte Carlo analysis) */
int optim_goal_eval(const OptGoal *g, const Dataset *ds, double *cost,
                    double *worst, char *err, int errlen)
{
    CVec v;
    double sum = 0, wv = 0;
    int i, n = 0;

    if (!expr_eval(g->expr, ds, &v, err, errlen)) {
        char e2[200];
        snprintf(e2, sizeof e2, "%s", err);
        snprintf(err, errlen, "%s: %s", g->name, e2);
        return 0;
    }
    for (i = 0; i < v.n; i++) {
        double x = (v.n > 1 && ds->npts == v.n) ? ds->re[0][i] : 0;
        double y = v.iscomplex ? hypot(v.re[i], v.im[i]) : v.re[i];
        double d = 0;
        if (v.n > 1 && ((g->has0 && x < g->x0) || (g->has1 && x > g->x1)))
            continue;
        if (!isfinite(y)) y = (g->op == '>') ? -1e30 : 1e30;
        if (g->op == '<') {
            if (y > g->val) d = y - g->val;
            if (!n || y > wv) wv = y;
        } else if (g->op == '>') {
            if (y < g->val) d = g->val - y;
            if (!n || y < wv) wv = y;
        } else {
            d = y - g->val;
            if (!n || fabs(y - g->val) > fabs(wv - g->val)) wv = y;
        }
        sum += d * d;
        n++;
    }
    cvec_free(&v);
    if (!n) {
        snprintf(err, errlen, "%s: no point between Start and Stop", g->name);
        return 0;
    }
    *cost = g->w * sum / n;
    *worst = wv;
    return 1;
}

/* ================================================================== */
/* xmds -opteval design.dsn original.dsn values.txt                   */
/* ================================================================== */
int optim_eval_main(int argc, char **argv)
{
    OptSetup S;
    char err[256], dir[1024], line[512];
    double cost = 0, worst[MAXGOAL];
    FILE *f;
    int i, ok = 1;
    const char *ng = getenv("XMDS_NGSPICE");

    if (argc != 5) {
        fprintf(stderr, "usage: xmds -opteval design.dsn original.dsn "
                "values.txt\n");
        return 2;
    }
    complib_init();
    if (ng && *ng) sim_set_ngspice_path(ng);
    memset(worst, 0, sizeof worst);
    if (!design_load(argv[2])) {
        fprintf(stderr, "xmds: cannot load %s\n", argv[2]);
        ok = 0;
    }
    if (ok && argv[3][0]) {
        /* sub-designs and data files are relative to the original */
        strlcpy0(D->filename, argv[3], sizeof D->filename);
        hier_resolve_all();
    }
    /* the values chosen by ASCO */
    if (ok && !(f = fopen(argv[4], "r"))) {
        fprintf(stderr, "xmds: cannot read %s\n", argv[4]);
        ok = 0;
    }
    if (ok) {
        while (fgets(line, sizeof line, f)) {
            char n[NAMELEN], v[VALLEN];
            char *e;
            if (line[0] == '*') continue;
            line[strcspn(line, "\r\n")] = 0;
            if (!hier_split_assign(line, n, sizeof n, v, sizeof v)) continue;
            e = var_entry(n, NULL);
            if (!e) {
                fprintf(stderr, "xmds: %s is not a VAR entry\n", n);
                ok = 0;
                continue;
            }
            snprintf(e, VALLEN, "%s=%s", n, v);
        }
        fclose(f);
    }
    if (ok && !optim_setup(&S, err, sizeof err)) {
        fprintf(stderr, "xmds: %s\n", err);
        ok = 0;
    }
    if (ok) {
        if (!getcwd(dir, sizeof dir)) strcpy(dir, ".");
        if (!sim_run_batch(dir, err, sizeof err)) {
            fprintf(stderr, "xmds: %s\n", err);
            ok = 0;
        }
    }
    for (i = 0; ok && i < S.ng; i++) {
        double c;
        if (!goal_error(&S.g[i], &c, &worst[i], err, sizeof err)) {
            fprintf(stderr, "xmds: %s\n", err);
            ok = 0;
        } else
            cost += c;
    }
    if (!ok || !isfinite(cost)) cost = BADCOST;
    printf("COST = %.9g\n", cost);
    for (i = 0; ok && i < S.ng; i++)
        printf("%s = %.9g\n", S.g[i].name, worst[i]);
    return 0;
}

/* ================================================================== */
/* GUI: run ASCO                                                      */
/* ================================================================== */
static char   asco_path[512] = "asco";
static pid_t  opt_pid = -1;
static int    opt_fd = -1;
static char  *olog;
static size_t ologlen, ologcap;
static char   optdir[1024];
static int    optseq;                   /* debug mode: opt-1, opt-2, ... */
static char   opt_design[1024];      /* D->filename when started */
static Design *opt_D;
static int    opt_stopped;
static OptSetup OS;

const char *optim_asco_path(void) { return asco_path; }
const char *optim_log(void) { return olog ? olog : ""; }
int optim_running(void) { return opt_pid > 0; }

void optim_set_asco_path(const char *p)
{
    if (p && *p) strlcpy0(asco_path, p, sizeof asco_path);
}

static void olog_add(const char *s, size_t n)
{
    if (ologlen + n + 1 > ologcap) {
        ologcap = (ologlen + n + 1) * 2;
        olog = realloc(olog, ologcap);
    }
    memcpy(olog + ologlen, s, n);
    ologlen += n;
    olog[ologlen] = 0;
}

static void host_name(char *h, int len)
{
    char *dot;
    if (gethostname(h, len) != 0) strlcpy0(h, "localhost", len);
    h[len - 1] = 0;
    dot = strchr(h, '.');
    if (dot) *dot = 0;
}

static void rm_tree(const char *path)
{
    DIR *d = opendir(path);
    struct dirent *e;
    if (!d) { unlink(path); return; }
    while ((e = readdir(d))) {
        char p[1200];
        struct stat st;
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(p, sizeof p, "%s/%s", path, e->d_name);
        if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode)) rm_tree(p);
        else unlink(p);
    }
    closedir(d);
    rmdir(path);
}

/* shell single quoting */
static void sq(FILE *f, const char *s)
{
    fputc('\'', f);
    for (; *s; s++) {
        if (*s == '\'') fputs("'\\''", f);
        else fputc(*s, f);
    }
    fputc('\'', f);
}

static int write_extract(const char *name)
{
    char fn[1200];
    FILE *f;
    snprintf(fn, sizeof fn, "%s/extract/%s", optdir, name);
    f = fopen(fn, "w");
    if (!f) return 0;
    fprintf(f, "# Info #\nName:%s\nSymbol:Z%s\nUnit:-\nAnalysis type:AC\n"
            "Definition:written by xMDS\nNote:\n#\n\n# Commands #\n#\n\n"
            "# Post Processing #\nMEASURE_VAR: #SYMBOL#: SEARCH_FOR:'%s ='\n"
            "#\n", name, name, name);
    return fclose(f) == 0;
}

static int write_files(char *err, int errlen)
{
    char fn[1200], self[1024];
    FILE *f;
    char *s;
    ssize_t n;
    int i;

    if (sim_debug())
        /* debug mode: a new directory, the previous ones are kept */
        snprintf(optdir, sizeof optdir, "%s/opt-%d", sim_tmpdir(), ++optseq);
    else {
        snprintf(optdir, sizeof optdir, "%s/opt", sim_tmpdir());
        rm_tree(optdir);
    }
    snprintf(fn, sizeof fn, "%s/extract", optdir);
    if (mkdir(optdir, 0700) != 0 || mkdir(fn, 0700) != 0) {
        snprintf(err, errlen, "cannot create %s", fn);
        return 0;
    }
    /* the design as it is now (also when not saved) */
    snprintf(fn, sizeof fn, "%s/design.dsn", optdir);
    f = fopen(fn, "w");
    if (!f) goto fail;
    s = design_serialize(1);
    fputs(s, f);
    free(s);
    if (fclose(f) != 0) goto fail;

    snprintf(fn, sizeof fn, "%s/opt.txt", optdir);
    f = fopen(fn, "w");
    if (!f) goto fail;
    fprintf(f, "* xMDS optimizer variables (ASCO replaces #name#)\n");
    for (i = 0; i < OS.nv; i++)
        fprintf(f, "%s=#%s#\n", OS.v[i].name, OS.v[i].name);
    if (fclose(f) != 0) goto fail;

    snprintf(fn, sizeof fn, "%s/opt.cfg", optdir);
    f = fopen(fn, "w");
    if (!f) goto fail;
    fprintf(f, "#Optimization Flow#\nAlter:no\nMonteCarlo:no\n"
            "AlterMC cost:0.00\nExecuteRF:no\nSomethingElse:\n#\n\n");
    fprintf(f, "#DE#\nchoice of method:%d\nmaximum no. of iterations:%d\n"
            "Output refresh cycle:2\nNo. of parents NP:%d\nConstant F:%g\n"
            "Crossover factor CR:%g\n"
            "Seed for pseudo random number generator:%d\n"
            "Minimum Cost Variance:%g\nCost objectives:10\n"
            "Cost constraints:100\n#\n\n",
            OS.method, OS.iter, OS.np, OS.F, OS.CR, OS.seed, OS.costvar);
    fprintf(f, "# Parameters #\n");
    for (i = 0; i < OS.nv; i++)
        fprintf(f, "%s:#%s#:%.9g:%.9g:%.9g:%s_DOUBLE:OPT\n", OS.v[i].name,
                OS.v[i].name, OS.v[i].init, OS.v[i].lo, OS.v[i].hi,
                OS.v[i].islog ? "LOG" : "LIN");
    fprintf(f, "#\n\n# Measurements #\nCOST:---:MIN:0\n");
    for (i = 0; i < OS.ng; i++)
        fprintf(f, "%s:---:MON:0\n", OS.g[i].name);
    fprintf(f, "#\n\n# Post Processing #\n#\n\n#this is the last line\n");
    if (fclose(f) != 0) goto fail;

    if (!write_extract("COST")) goto fail;
    for (i = 0; i < OS.ng; i++)
        if (!write_extract(OS.g[i].name)) goto fail;

    n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n <= 0) strcpy(self, "xmds");
    else self[n] = 0;
    snprintf(fn, sizeof fn, "%s/general.sh", optdir);
    f = fopen(fn, "w");
    if (!f) goto fail;
    fprintf(f, "#! /bin/sh\n# written by xMDS: one evaluation for ASCO\n"
            "XMDS_NGSPICE=");
    sq(f, sim_ngspice_path());
    fprintf(f, "\nexport XMDS_NGSPICE\nexec ");
    sq(f, self);
    fprintf(f, " -opteval design.dsn ");
    {
        /* ASCO runs in the temporary directory: the original path (for
           sub-designs, model and Touchstone files) must be absolute */
        char abs[PATH_MAX + 1100], cwd[PATH_MAX];
        if (D->filename[0] == '/' || !D->filename[0])
            strlcpy0(abs, D->filename, sizeof abs);
        else if (!realpath(D->filename, abs)) {
            if (!getcwd(cwd, sizeof cwd)) cwd[0] = 0;
            snprintf(abs, sizeof abs, "%s/%s", cwd, D->filename);
        }
        sq(f, abs);
    }
    fprintf(f, " \"$1.txt\" > \"$2.out\" 2>> opteval.err\n");
    if (fclose(f) != 0) goto fail;
    chmod(fn, 0755);
    return 1;
fail:
    snprintf(err, errlen, "cannot write %s", fn);
    return 0;
}

/* best evaluation in <host>.log: minimum cost; values of the variables
   and of the goals */
typedef struct {
    int    found, nlines;
    double cost, goalcost;
    double var[MAXOPTVAR], goal[MAXGOAL];
} OptBest;

/* read the lines added to <host>.log since *off (complete lines only) */
static void scan_log(OptBest *b, long *off)
{
    char host[256], fn[1400], line[4096];
    FILE *f;
    host_name(host, sizeof host);
    snprintf(fn, sizeof fn, "%s/%s.log", optdir, host);
    f = fopen(fn, "r");
    if (!f) return;
    if (fseek(f, *off, SEEK_SET) != 0) { fclose(f); return; }
    while (fgets(line, sizeof line, f)) {
        char *tok[256];
        int nt = 0, i, k;
        double cost = 0, gc = 0, var[MAXOPTVAR], goal[MAXGOAL];
        int okc = 0, nvf = 0;
        char *p = line;
        if (!strchr(line, '\n')) break;        /* still being written */
        *off = ftell(f);
        line[strcspn(line, "\r\n")] = 0;
        while (nt < 256) {
            tok[nt++] = p;
            p = strchr(p, ':');
            if (!p) break;
            *p++ = 0;
        }
        memset(goal, 0, sizeof goal);
        for (i = 0; i + 1 < nt; i += 2) {
            char *nm = tok[i];
            double v = strtod(tok[i + 1], NULL);
            while (*nm == ' ' || *nm == '+' || *nm == '-') nm++;
            if (!strcmp(nm, "cost")) { cost = v; okc = 1; continue; }
            if (!strcmp(nm, "COST")) { gc = v; continue; }
            for (k = 0; k < OS.nv; k++)
                if (!strcmp(nm, OS.v[k].name)) { var[k] = v; nvf++; }
            for (k = 0; k < OS.ng; k++)
                if (!strcmp(nm, OS.g[k].name)) goal[k] = v;
        }
        if (!okc || nvf != OS.nv || gc >= BADCOST * 0.5) continue;
        b->nlines++;
        if (!b->found || gc < b->goalcost) {
            b->found = 1;
            b->cost = cost;
            b->goalcost = gc;
            memcpy(b->var, var, sizeof var);
            memcpy(b->goal, goal, sizeof goal);
        }
    }
    fclose(f);
}

static void read_best(OptBest *b)
{
    long off = 0;
    memset(b, 0, sizeof *b);
    scan_log(b, &off);
}

/* progress, once a second while ASCO runs */
static OptBest live;
static long    live_off;
static XtIntervalId tick_id;

static void opt_tick(XtPointer cd, XtIntervalId *id)
{
    (void)cd; (void)id;
    tick_id = 0;
    if (opt_pid <= 0) return;
    scan_log(&live, &live_off);
    if (live.found)
        status("optimizing: %d evaluations, best cost %.4g%s  "
               "(PERFORM > Stop Optimization)", live.nlines, live.goalcost,
               live.goalcost == 0 ? " = all goals met" : "");
    else
        status("optimizing: %d evaluations ...", live.nlines);
    tick_id = XtAppAddTimeOut(app, 1000, opt_tick, NULL);
}

/* v written like the original text: "1.85mm" -> "1.8412mm" */
static void fmt_like(const char *orig, double v, char *out, int outlen)
{
    char *end;
    double num, mul;
    const char *rest;
    char one[64];
    strtod(orig, &end);
    rest = end;
    while (*rest == ' ') rest++;
    if (end != orig && *rest && strlen(rest) < 20) {
        snprintf(one, sizeof one, "1%s", rest);
        if (parse_value(one, &mul) && mul > 0 && parse_value(orig, &num)) {
            snprintf(out, outlen, "%.5g%s", v / mul, rest);
            return;
        }
    }
    snprintf(out, outlen, "%.6g", v);
}

static void apply_values(const OptBest *b)
{
    int i;
    undo_push();
    for (i = 0; i < OS.nv; i++) {
        char *e = var_entry(OS.v[i].name, NULL);
        char val[VALLEN];
        if (!e) continue;
        fmt_like(OS.v[i].orig, b->var[i], val, sizeof val);
        snprintf(e, VALLEN, "%s=%s", OS.v[i].name, val);
    }
    design_modified();
    schem_redraw();
    sim_run();
}

static void optim_finished(int wstatus)
{
    OptBest b;
    char msg[4096];
    int i, len = 0, same;

    textwin_show("optlog?", NULL, olog);
    if (WIFEXITED(wstatus) && WEXITSTATUS(wstatus) == 127) {
        dlg_error("could not execute ASCO.\n"
                  "Set the path with SET > ASCO Path, or the\n"
                  "XMDS_ASCO environment variable.");
        status("optimization failed");
        return;
    }
    read_best(&b);
    if (!b.found) {
        char fn[1200], e[300] = "";
        FILE *f;
        snprintf(fn, sizeof fn, "%s/opteval.err", optdir);
        f = fopen(fn, "r");
        if (f) {
            size_t n = fread(e, 1, sizeof e - 1, f);
            e[n] = 0;
            fclose(f);
        }
        snprintf(msg, sizeof msg, "the optimizer found no valid point%s%s",
                 e[0] ? ":\n" : ".\nSee WINDOW > Optimizer Log.", e);
        dlg_error(msg);
        status("optimization failed");
        textwin_show("optlog", "OPTIMIZER LOG", olog);
        return;
    }
    same = opt_D == D && !strcmp(opt_design, D->filename);
    len += snprintf(msg + len, sizeof msg - len,
                    "Optimization %s after %d evaluations.\n"
                    "Best cost %.4g (start %.4g): %s.\n\n",
                    opt_stopped ? "stopped" : "finished", b.nlines,
                    b.goalcost, OS.cost0, b.goalcost == 0 ? "all goals are met"
                    : "some goals are not met");
    for (i = 0; i < OS.nv && len < (int)sizeof msg - 200; i++) {
        char nv[VALLEN];
        fmt_like(OS.v[i].orig, b.var[i], nv, sizeof nv);
        len += snprintf(msg + len, sizeof msg - len, "  %s = %s   (was %s)\n",
                        OS.v[i].name, nv, OS.v[i].orig);
    }
    len += snprintf(msg + len, sizeof msg - len, "\n");
    for (i = 0; i < OS.ng && len < (int)sizeof msg - 200; i++)
        len += snprintf(msg + len, sizeof msg - len,
                        "  %s: %s %c %g  -> worst %.4g\n", OS.g[i].name,
                        OS.g[i].expr, OS.g[i].op, OS.g[i].val, b.goal[i]);
    status("optimization %s: best cost %.4g (%d evaluations)",
           opt_stopped ? "stopped" : "done", b.goalcost, b.nlines);
    if (b.goalcost >= OS.cost0) {
        len += snprintf(msg + len, sizeof msg - len,
                        "\nNo point better than the starting design was "
                        "found:\nthe design is left unchanged.");
        dlg_message("OPTIMIZATION", msg);
        return;
    }
    if (!same) {
        len += snprintf(msg + len, sizeof msg - len,
                        "\n(another design is open: values not applied)");
        dlg_message("OPTIMIZATION", msg);
        return;
    }
    snprintf(msg + len, sizeof msg - len,
             "\nWrite these values into the VAR blocks and simulate?");
    if (dlg_question(msg)) apply_values(&b);
}

static void opt_input(XtPointer cd, int *fd, XtInputId *id)
{
    char buf[4096];
    int myfd = *fd;
    XtInputId myid = *id;
    ssize_t n = read(myfd, buf, sizeof buf - 1);
    (void)cd;
    if (n > 0) {
        olog_add(buf, (size_t)n);
        textwin_show("optlog?", NULL, olog);
        return;
    }
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
    {
        int st = 0;
        XtRemoveInput(myid);
        close(myfd);
        opt_fd = -1;
        if (opt_pid > 0) waitpid(opt_pid, &st, 0);
        opt_pid = -1;
        if (tick_id) { XtRemoveTimeOut(tick_id); tick_id = 0; }
        optim_finished(st);
    }
}

void optim_start(void)
{
    char err[300];
    int pfd[2];
    const char *ap = getenv("XMDS_ASCO");

    if (opt_pid > 0) { status("the optimizer is already running"); return; }
    if (monte_running()) {
        status("a Monte Carlo analysis is running");
        return;
    }
    if (sim_running()) { status("a simulation is running"); return; }
    if (monte_running()) { status("a Monte Carlo analysis is running"); return; }
    if (ap && *ap && !strcmp(asco_path, "asco")) optim_set_asco_path(ap);
    if (!optim_setup(&OS, err, sizeof err)) { dlg_error(err); return; }
    if (!write_files(err, sizeof err)) { dlg_error(err); return; }
    /* one simulation of the design as it is, to catch netlist and goal
       errors before ASCO starts; its results go to the displays */
    {
        double c, w, cost = 0;
        int i;
        status("optimizer: checking the goals ...");
        XmUpdateDisplay(toplevel);
        if (!sim_run_batch(optdir, err, sizeof err)) {
            plots_redraw_all();
            dlg_error(err);
            status("optimization not started");
            return;
        }
        plots_redraw_all();
        for (i = 0; i < OS.ng; i++) {
            if (!goal_error(&OS.g[i], &c, &w, err, sizeof err)) {
                dlg_error(err);
                status("optimization not started");
                return;
            }
            cost += c;
        }
        OS.cost0 = cost;
    }
    if (pipe(pfd) < 0) { dlg_error("pipe() failed"); return; }
    ologlen = 0;
    if (olog) olog[0] = 0;
    opt_stopped = 0;
    memset(&live, 0, sizeof live);
    live_off = 0;
    opt_D = D;
    strlcpy0(opt_design, D->filename, sizeof opt_design);
    opt_pid = fork();
    if (opt_pid < 0) {
        dlg_error("fork() failed");
        close(pfd[0]);
        close(pfd[1]);
        return;
    }
    if (opt_pid == 0) {
        int devnull = open("/dev/null", O_RDONLY);
        setpgid(0, 0);
        if (devnull >= 0) { dup2(devnull, 0); close(devnull); }
        dup2(pfd[1], 1);
        dup2(pfd[1], 2);
        close(pfd[0]);
        close(pfd[1]);
        if (chdir(optdir) != 0) _exit(126);
        execlp(asco_path, asco_path, "-general", "opt.txt", (char *)NULL);
        fprintf(stderr, "cannot execute %s: %s\n", asco_path, strerror(errno));
        _exit(127);
    }
    setpgid(opt_pid, opt_pid);
    close(pfd[1]);
    opt_fd = pfd[0];
    XtAppAddInput(app, opt_fd, (XtPointer)XtInputReadMask, opt_input, NULL);
    tick_id = XtAppAddTimeOut(app, 1000, opt_tick, NULL);
    status("optimizing %d variable(s) for %d goal(s) with %s, starting "
           "cost %.4g ...", OS.nv, OS.ng, asco_path, OS.cost0);
}

void optim_stop(void)
{
    if (opt_pid > 0) {
        opt_stopped = 1;
        kill(-opt_pid, SIGTERM);
        status("stopping the optimizer ...");
    } else
        status("no optimization running");
}

void optim_cleanup(void)
{
    if (opt_pid > 0) {
        kill(-opt_pid, SIGKILL);
        waitpid(opt_pid, NULL, 0);
        opt_pid = -1;
    }
    if (optdir[0] && !sim_debug()) rm_tree(optdir);
}
