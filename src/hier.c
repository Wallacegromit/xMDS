/*
 * xMDS - hier.c : hierarchical design
 *
 * A design (.dsn) can be placed in another design as a SUB component.
 * The PORT components of the sub-design (numbered 1..N) become the pins
 * of the SUB symbol; its sources, analyses and displays are ignored, so
 * every sub-design can still be simulated on its own.  Its VAR
 * variables are the parameters of the SUB, overridden per instance by
 * the "Params" field ("W=1.2mm L=19mm").
 *
 * This file holds
 *   - the expression evaluator used for parameter values (numbers with
 *     engineering suffixes, variables, + - * / ^, a few functions) and
 *     the variable scope of the design being netlisted;
 *   - the resolution of sub-design file names;
 *   - the SUB component definitions, one per sub-design file, built
 *     from its ports (pins: odd port numbers on the left, even on the
 *     right, from the top);
 *   - the push / pop navigation stack.
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>
#include <limits.h>
#include <sys/stat.h>
#include "xmds.h"

/* ================================================================== */
/* variable scope and expression evaluation                           */
/* ================================================================== */
#define MAXSCOPE 64
typedef struct { char name[NAMELEN]; double v; } PVar;
static PVar scope[MAXSCOPE];
static int  nscope;

void hier_scope_clear(void) { nscope = 0; }

void hier_scope_set(const char *name, double v)
{
    int i;
    for (i = 0; i < nscope; i++)
        if (!strcasecmp(scope[i].name, name)) { scope[i].v = v; return; }
    if (nscope < MAXSCOPE) {
        strlcpy0(scope[nscope].name, name, NAMELEN);
        scope[nscope++].v = v;
    }
}

int hier_scope_get(const char *name, double *v)
{
    int i;
    for (i = 0; i < nscope; i++)
        if (!strcasecmp(scope[i].name, name)) { *v = scope[i].v; return 1; }
    return 0;
}

int hier_scope_count(void) { return nscope; }

void hier_scope_item(int i, const char **name, double *v)
{
    *name = scope[i].name;
    *v = scope[i].v;
}

typedef struct { const char *p; int err; } Ev;

static double ev_expr(Ev *e);

static void ev_ws(Ev *e)
{
    while (isspace((unsigned char)*e->p)) e->p++;
}

static double ev_primary(Ev *e)
{
    ev_ws(e);
    if (*e->p == '(' || *e->p == '{') {
        char close = *e->p == '(' ? ')' : '}';
        double v;
        e->p++;
        v = ev_expr(e);
        ev_ws(e);
        if (*e->p != close) { e->err = 1; return 0; }
        e->p++;
        return v;
    }
    if (isdigit((unsigned char)*e->p) || *e->p == '.') {
        /* number with an engineering suffix: 1.2mm, 3k, 10meg, 2e-3 */
        char buf[64], *end;
        const char *s = e->p;
        double v;
        size_t n;
        strtod(s, &end);
        if (end == s) { e->err = 1; return 0; }
        while (isalpha((unsigned char)*end)) end++;
        n = (size_t)(end - s);
        if (n >= sizeof buf) { e->err = 1; return 0; }
        memcpy(buf, s, n);
        buf[n] = 0;
        if (!parse_value(buf, &v)) { e->err = 1; return 0; }
        e->p = end;
        return v;
    }
    if (isalpha((unsigned char)*e->p) || *e->p == '_') {
        char id[NAMELEN];
        int n = 0;
        double v;
        while ((isalnum((unsigned char)*e->p) || *e->p == '_') &&
               n < NAMELEN - 1)
            id[n++] = *e->p++;
        id[n] = 0;
        ev_ws(e);
        if (*e->p == '(') {
            static const struct { const char *n; double (*f)(double); } fn[] = {
                {"sqrt", sqrt}, {"exp", exp}, {"log", log}, {"ln", log},
                {"log10", log10}, {"sin", sin}, {"cos", cos}, {"tan", tan},
                {"atan", atan}, {"asin", asin}, {"acos", acos},
                {"sinh", sinh}, {"cosh", cosh}, {"tanh", tanh},
                {"abs", fabs}, {"floor", floor}, {"ceil", ceil}
            };
            size_t k;
            double a;
            e->p++;
            a = ev_expr(e);
            ev_ws(e);
            if (!strcasecmp(id, "pow") || !strcasecmp(id, "atan2") ||
                !strcasecmp(id, "min") || !strcasecmp(id, "max")) {
                double b;
                if (*e->p != ',') { e->err = 1; return 0; }
                e->p++;
                b = ev_expr(e);
                ev_ws(e);
                if (*e->p != ')') { e->err = 1; return 0; }
                e->p++;
                if (!strcasecmp(id, "pow")) return pow(a, b);
                if (!strcasecmp(id, "atan2")) return atan2(a, b);
                if (!strcasecmp(id, "min")) return a < b ? a : b;
                return a > b ? a : b;
            }
            if (*e->p != ')') { e->err = 1; return 0; }
            e->p++;
            for (k = 0; k < sizeof fn / sizeof fn[0]; k++)
                if (!strcasecmp(id, fn[k].n)) return fn[k].f(a);
            e->err = 1;
            return 0;
        }
        if (hier_scope_get(id, &v)) return v;
        if (!strcasecmp(id, "pi")) return M_PI;
        e->err = 1;
        return 0;
    }
    e->err = 1;
    return 0;
}

static double ev_unary(Ev *e)
{
    ev_ws(e);
    if (*e->p == '-') { e->p++; return -ev_unary(e); }
    if (*e->p == '+') { e->p++; return ev_unary(e); }
    return ev_primary(e);
}

static double ev_power(Ev *e)
{
    double a = ev_unary(e);
    ev_ws(e);
    if (*e->p == '^' || (e->p[0] == '*' && e->p[1] == '*')) {
        e->p += *e->p == '^' ? 1 : 2;
        return pow(a, ev_power(e));
    }
    return a;
}

static double ev_term(Ev *e)
{
    double a = ev_power(e);
    for (;;) {
        ev_ws(e);
        if (*e->p == '*' && e->p[1] != '*') { e->p++; a *= ev_power(e); }
        else if (*e->p == '/') { e->p++; a /= ev_power(e); }
        else return a;
    }
}

static double ev_expr(Ev *e)
{
    double a = ev_term(e);
    for (;;) {
        ev_ws(e);
        if (*e->p == '+') { e->p++; a += ev_term(e); }
        else if (*e->p == '-') { e->p++; a -= ev_term(e); }
        else return a;
    }
}

/* evaluate a parameter value: a number ("1.2mm") or an expression of
   the variables in scope ("W", "{2*L}", "sqrt(Z1*Z2)").  Returns 1 on
   success. */
int hier_eval(const char *s, double *out)
{
    Ev e;
    double v;
    if (!s) return 0;
    if (parse_value(s, out)) return 1;
    e.p = s;
    e.err = 0;
    ev_ws(&e);
    if (!*e.p) return 0;
    v = ev_expr(&e);
    ev_ws(&e);
    if (e.err || *e.p || isnan(v)) return 0;
    *out = v;
    return 1;
}

/* split "name=value" (VAR lines and Params items) */
int hier_split_assign(const char *s, char *name, int nlen, char *val, int vlen)
{
    const char *eq = strchr(s, '=');
    int n;
    while (isspace((unsigned char)*s)) s++;
    if (!eq || eq == s) return 0;
    n = (int)(eq - s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) n--;
    if (n <= 0 || n >= nlen) return 0;
    memcpy(name, s, n);
    name[n] = 0;
    for (n = 0; name[n]; n++)
        if (!isalnum((unsigned char)name[n]) && name[n] != '_') return 0;
    eq++;
    while (isspace((unsigned char)*eq)) eq++;
    strlcpy0(val, eq, vlen);
    n = (int)strlen(val);
    while (n > 0 && isspace((unsigned char)val[n - 1])) val[--n] = 0;
    return 1;
}

/* the variables of the current design D, in file order; a variable
   named in the override list takes the override instead.  Returns 0 and
   the name of a variable that cannot be evaluated. */
int hier_scope_from_design(const PVarList *ovr, char *bad, int badlen)
{
    Comp *c;
    int i, k, ok = 1;
    hier_scope_clear();
    for (c = D->comps; c; c = c->next) {
        if (c->def->kind != CK_VAR) continue;
        for (i = 0; i < c->def->nparams; i++) {
            char name[NAMELEN], val[VALLEN];
            double v;
            int done = 0;
            if (!hier_split_assign(c->val[i], name, sizeof name, val,
                                   sizeof val))
                continue;
            for (k = 0; ovr && k < ovr->n; k++)
                if (!strcasecmp(ovr->name[k], name)) {
                    hier_scope_set(name, ovr->v[k]);
                    done = 1;
                }
            if (done) continue;
            if (hier_eval(val, &v)) hier_scope_set(name, v);
            else if (ok) {
                ok = 0;
                if (bad) snprintf(bad, badlen, "%s", name);
            }
        }
    }
    /* overrides of variables the sub-design does not declare */
    for (k = 0; ovr && k < ovr->n; k++) {
        double v;
        if (!hier_scope_get(ovr->name[k], &v))
            hier_scope_set(ovr->name[k], ovr->v[k]);
    }
    return ok;
}

/* ================================================================== */
/* file names                                                         */
/* ================================================================== */
/* a sub-design named in a design: absolute, relative to the directory
   of that design (base), or relative to the current directory */
int hier_resolve_path(const char *fn, const char *base, char *out, int outlen)
{
    const char *dslash = base ? strrchr(base, '/') : NULL;
    struct stat st;
    while (isspace((unsigned char)*fn)) fn++;
    if (!*fn) return 0;
    if (fn[0] != '/' && dslash) {
        snprintf(out, outlen, "%.*s/%s", (int)(dslash - base), base, fn);
        if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) return 1;
    }
    snprintf(out, outlen, "%s", fn);
    if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) return 1;
    if (!strchr(fn, '.')) {             /* "filter" -> "filter.dsn" */
        if (fn[0] != '/' && dslash)
            snprintf(out, outlen, "%.*s/%s.dsn", (int)(dslash - base), base, fn);
        else
            snprintf(out, outlen, "%s.dsn", fn);
        if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) return 1;
    }
    snprintf(out, outlen, "%s", fn);
    return 0;
}

/* ================================================================== */
/* SUB component definitions                                          */
/* ================================================================== */
typedef struct HDef {
    struct HDef *next;
    char     path[PATH_MAX];        /* real path of the sub-design   */
    time_t   mtime;
    off_t    size;
    CompDef  def;
    char    *symbol;
    char     msg[160];              /* problem found in the ports    */
} HDef;

static HDef *hdefs;

/* read the port numbers of a design file without loading it */
static int scan_ports(const char *path, int *nums, int max, char *msg,
                      int msglen)
{
    FILE *f = fopen(path, "r");
    char line[1200];
    int n = 0, inport = 0, i, j;
    msg[0] = 0;
    if (!f) { snprintf(msg, msglen, "cannot read %.120s", path); return -1; }
    if (!fgets(line, sizeof line, f) || strncmp(line, "XMDS", 4)) {
        fclose(f);
        snprintf(msg, msglen, "%.120s is not an xMDS design", path);
        return -1;
    }
    while (fgets(line, sizeof line, f)) {
        char kw[32], a[64];
        if (sscanf(line, "%31s", kw) != 1) continue;
        if (!strcmp(kw, "COMP")) {
            inport = sscanf(line, "%*s %63s", a) == 1 && !strcasecmp(a, "PORT");
            if (inport) {
                if (n >= max) {
                    snprintf(msg, msglen, "more than %d ports", max);
                    break;
                }
                nums[n++] = 0;
            }
        } else if (!strcmp(kw, "P") && inport) {
            int v;
            if (sscanf(line, "%*s %63s %d", a, &v) == 2 && !strcasecmp(a, "Num"))
                nums[n - 1] = v;
        } else if (strcmp(kw, "P"))
            inport = 0;
    }
    fclose(f);
    /* sort and check 1..N */
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && nums[j - 1] > nums[j]; j--) {
            int t = nums[j]; nums[j] = nums[j - 1]; nums[j - 1] = t;
        }
    for (i = 0; i < n && !msg[0]; i++)
        if (nums[i] != i + 1)
            snprintf(msg, msglen, "ports must be numbered 1..N (port %d "
                     "missing or used twice)", i + 1);
    return n;
}

static void build_def(HDef *h)
{
    const CompDef *base = complib_find("SUB");
    int nums[MAXPINS], n, nl, nr, rows, i, y0;
    char sym[2048], stem[64];
    const char *b = strrchr(h->path, '/'), *dot;
    size_t L;

    n = scan_ports(h->path, nums, MAXPINS, h->msg, sizeof h->msg);
    if (n < 0 || h->msg[0]) n = n < 0 ? 0 : n;
    h->def = *base;
    nl = (n + 1) / 2;
    nr = n / 2;
    rows = nl > nr ? nl : nr;
    if (rows < 1) rows = 1;
    y0 = -2 * ((rows - 1) / 2);
    h->def.npins = n;
    for (i = 0; i < n; i++) {
        int row = i / 2;
        h->def.pins[i][0] = (i % 2) ? 5 : -5;
        h->def.pins[i][1] = y0 + 2 * row;
    }
    b = b ? b + 1 : h->path;
    dot = strrchr(b, '.');
    L = dot ? (size_t)(dot - b) : strlen(b);
    if (L > 11) L = 11;
    memcpy(stem, b, L);
    stem[L] = 0;
    snprintf(sym, sizeof sym, "r -4 %g 4 %g;r -3.8 %g 3.8 %g;t 0 %g c %s",
             y0 - 1.2, y0 + 2.0 * (rows - 1) + 1.2,
             y0 - 1.0, y0 + 2.0 * (rows - 1) + 1.0,
             y0 + (rows - 1) * 1.0 + 0.35, stem);
    for (i = 0; i < n; i++) {
        char seg[96];
        int x = h->def.pins[i][0], y = h->def.pins[i][1];
        snprintf(seg, sizeof seg, ";l %d %d %g %d;t %g %g c %d", x, y,
                 x < 0 ? -4.0 : 4.0, y, x < 0 ? -4.5 : 4.5, y - 0.3, i + 1);
        if (strlen(sym) + strlen(seg) < sizeof sym) strcat(sym, seg);
    }
    free(h->symbol);
    h->symbol = xstrdup(sym);
    h->def.symbol = h->symbol;
    complib_finish_def(&h->def);
}

/* the definition of a SUB whose File is fn, in a design saved as base;
   NULL if the file cannot be found */
const CompDef *hier_def_for(const char *fn, const char *base, char *path,
                            int pathlen)
{
    char p[PATH_MAX + 100], full[PATH_MAX];
    struct stat st;
    HDef *h;
    if (!hier_resolve_path(fn, base, p, sizeof p)) {
        if (path) snprintf(path, pathlen, "%s", p);
        return NULL;
    }
    if (!realpath(p, full)) strlcpy0(full, p, sizeof full);
    if (path) snprintf(path, pathlen, "%s", full);
    if (stat(full, &st) != 0) return NULL;
    for (h = hdefs; h; h = h->next)
        if (!strcmp(h->path, full)) break;
    if (!h) {
        h = calloc(1, sizeof *h);
        strlcpy0(h->path, full, sizeof h->path);
        h->next = hdefs;
        hdefs = h;
        h->mtime = (time_t)-1;
    }
    if (h->mtime != st.st_mtime || h->size != st.st_size) {
        h->mtime = st.st_mtime;
        h->size = st.st_size;
        build_def(h);                   /* the definition is updated in
                                           place: every instance follows */
    }
    return &h->def;
}

/* the problem found in the ports of a sub-design, or "" */
const char *hier_def_problem(const CompDef *d)
{
    HDef *h;
    for (h = hdefs; h; h = h->next)
        if (&h->def == d) return h->msg;
    return "";
}

int hier_is_sub(const Comp *c)
{
    return c && !strcmp(c->def->name, "SUB");
}

/* give a SUB the pins of its sub-design (after load, edit or a change
   of the sub-design file) */
void hier_resolve(Comp *c)
{
    const CompDef *d;
    if (!hier_is_sub(c)) return;
    d = hier_def_for(comp_param(c, "File"), D->filename, NULL, 0);
    c->def = d ? d : complib_find("SUB");
}

void hier_resolve_all(void)
{
    Comp *c;
    for (c = D->comps; c; c = c->next) hier_resolve(c);
}

/* ================================================================== */
/* navigation                                                         */
/* ================================================================== */
#define MAXDEPTH 32
static char nav_stack[MAXDEPTH][1024];
static int  nav_n;

void hier_nav_push(const char *parent)
{
    if (nav_n == MAXDEPTH) {
        memmove(nav_stack, nav_stack + 1, (MAXDEPTH - 1) * sizeof nav_stack[0]);
        nav_n--;
    }
    strlcpy0(nav_stack[nav_n++], parent, sizeof nav_stack[0]);
}

const char *hier_nav_pop(void)
{
    return nav_n ? nav_stack[--nav_n] : NULL;
}

void hier_nav_reset(void) { nav_n = 0; }
int  hier_nav_depth(void) { return nav_n; }
