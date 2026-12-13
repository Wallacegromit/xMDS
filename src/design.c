/*
 * xMDS - design.c : design database, file I/O and undo
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdarg.h>
#include <math.h>
#include <limits.h>
#include "xmds.h"

static Design the_design;
Design *D = &the_design;

#define MAXUNDO 100
static char *undo_stack[MAXUNDO];
static int   nundo;
static char *redo_stack[MAXUNDO];
static int   nredo;

/* --------------------------------------------------------------- */
void xform_pt(int rot, int mir, double x, double y, double *ox, double *oy)
{
    int k;
    if (mir) x = -x;
    for (k = 0; k < (rot & 3); k++) {
        double t = x;
        x = -y;
        y = t;
    }
    *ox = x;
    *oy = y;
}

void comp_pin_pos(const Comp *c, int pin, int *x, int *y)
{
    double tx, ty;
    xform_pt(c->rot, c->mir, c->def->pins[pin][0], c->def->pins[pin][1],
             &tx, &ty);
    *x = c->x + (int)lrint(tx);
    *y = c->y + (int)lrint(ty);
}

void comp_bbox(const Comp *c, double bb[4])
{
    double x[4], y[4], src[4];
    int i;
    if (c->def->kind == CK_TEXT) {
        const char *t = comp_param(c, "Text"), *p;
        int lines = 1, cur = 0, maxl = 1;
        for (p = t; *p; p++) {
            if (p[0] == '\\' && p[1] == 'n') { lines++; cur = 0; p++; continue; }
            if (++cur > maxl) maxl = cur;
        }
        bb[0] = c->x; bb[1] = c->y - 0.6;
        bb[2] = c->x + maxl * 0.62; bb[3] = c->y - 0.6 + lines * 1.1;
        return;
    }
    memcpy(src, c->def->bbox, sizeof src);
    xform_pt(c->rot, c->mir, src[0], src[1], &x[0], &y[0]);
    xform_pt(c->rot, c->mir, src[2], src[1], &x[1], &y[1]);
    xform_pt(c->rot, c->mir, src[2], src[3], &x[2], &y[2]);
    xform_pt(c->rot, c->mir, src[0], src[3], &x[3], &y[3]);
    bb[0] = bb[1] = 1e9; bb[2] = bb[3] = -1e9;
    for (i = 0; i < 4; i++) {
        if (x[i] < bb[0]) bb[0] = x[i];
        if (x[i] > bb[2]) bb[2] = x[i];
        if (y[i] < bb[1]) bb[1] = y[i];
        if (y[i] > bb[3]) bb[3] = y[i];
    }
    bb[0] += c->x; bb[2] += c->x; bb[1] += c->y; bb[3] += c->y;
}

/* --------------------------------------------------------------- */
Comp *comp_find(const char *name)
{
    Comp *c;
    for (c = D->comps; c; c = c->next)
        if (!strcasecmp(c->name, name)) return c;
    return NULL;
}

void comp_unique_name(Comp *c)
{
    int n;
    char buf[NAMELEN];
    for (n = 1; n < 100000; n++) {
        Comp *o;
        snprintf(buf, sizeof buf, "%s%d", c->def->prefix, n);
        for (o = D->comps; o; o = o->next)
            if (o != c && !strcasecmp(o->name, buf)) break;
        if (!o) break;
    }
    strlcpy0(c->name, buf, NAMELEN);
}

Comp *comp_new(const CompDef *def, int x, int y)
{
    Comp *c = calloc(1, sizeof *c), **pp;
    int i;
    c->def = def;
    c->x = x;
    c->y = y;
    for (i = 0; i < def->nparams; i++)
        strlcpy0(c->val[i], def->params[i].def, VALLEN);
    /* append to keep a stable order */
    for (pp = &D->comps; *pp; pp = &(*pp)->next)
        ;
    *pp = c;
    comp_unique_name(c);
    return c;
}

const char *comp_param(const Comp *c, const char *pname)
{
    int i = param_index(c->def, pname);
    return i >= 0 ? c->val[i] : "";
}

void comp_set_param(Comp *c, const char *pname, const char *val)
{
    int i = param_index(c->def, pname);
    if (i >= 0) strlcpy0(c->val[i], val, VALLEN);
}

/* the model of a component: "int" (the built-in model), "s2p" (a
   Touchstone file) or "spice" (an external SPICE model file).
   The parameter Type says it; a device with a File and no Type (a
   design made before 2.3b) keeps using the external model, and an
   S1P / S2P block is always a Touchstone model. */
const char *comp_model_type(const Comp *c)
{
    const char *t = comp_param(c, "Type");

    if (!strcmp(c->def->name, "S1P") || !strcmp(c->def->name, "S2P"))
        return "s2p";
    while (isspace((unsigned char)*t)) t++;
    if (!strcasecmp(t, "s2p")) return "s2p";
    if (!strcasecmp(t, "spice")) return "spice";
    if (!strcasecmp(t, "int")) return "int";
    return c->def->modtype && *comp_param(c, "File") ? "spice" : "int";
}

/* is parameter i of d used with this model type?
   - the parameters of a .model card belong to the built-in model,
   - File holds the model of the s2p and the spice model,
   - Model names the model inside that file,
   - Section is the .lib section of File to pull in (spice only),
   - everything else (the value, the package, the losses) is the
     built-in model and does not apply to a measured Touchstone file;
   parts without the choice (S1P, S2P, SUB, ...) show every parameter */
int param_visible(const CompDef *d, int i, const char *type)
{
    const char *nm = d->params[i].name;

    if (!type || !*type) return 1;
    if (d->params[i].model) return !strcmp(type, "int");
    if (param_choice(d) < 0) return 1;
    if (!strcasecmp(nm, "File")) return strcmp(type, "int") != 0;
    if (!strcasecmp(nm, "Model")) return !strcmp(type, "spice");
    if (!strcasecmp(nm, "Section")) return !strcmp(type, "spice");
    return strcmp(type, "s2p") != 0;
}

void comp_delete(Comp *c)
{
    Comp **pp;
    for (pp = &D->comps; *pp; pp = &(*pp)->next)
        if (*pp == c) { *pp = c->next; free(c); return; }
}

Wire *wire_new(int x1, int y1, int x2, int y2)
{
    Wire *w = calloc(1, sizeof *w), **pp;
    w->x1 = x1; w->y1 = y1; w->x2 = x2; w->y2 = y2;
    for (pp = &D->wires; *pp; pp = &(*pp)->next)
        ;
    *pp = w;
    return w;
}

void wire_delete(Wire *w)
{
    Wire **pp;
    for (pp = &D->wires; *pp; pp = &(*pp)->next)
        if (*pp == w) { *pp = w->next; free(w); return; }
}

/* remove zero length and duplicated wires, merge collinear overlaps */
void wires_cleanup(void)
{
    Wire *w, *nx, *o;
    for (w = D->wires; w; w = nx) {
        nx = w->next;
        if (w->x1 == w->x2 && w->y1 == w->y2) { wire_delete(w); continue; }
        for (o = D->wires; o; o = o->next) {
            if (o == w) continue;
            if ((o->x1 == w->x1 && o->y1 == w->y1 && o->x2 == w->x2 &&
                 o->y2 == w->y2) ||
                (o->x1 == w->x2 && o->y1 == w->y2 && o->x2 == w->x1 &&
                 o->y2 == w->y1)) {
                wire_delete(w);
                break;
            }
        }
    }
}

/* --------------------------------------------------------------- */
Plot *plot_new(void)
{
    Plot *p = calloc(1, sizeof *p), **pp;
    int n = 1;
    Plot *o;
    for (;;) {
        snprintf(p->name, NAMELEN, "DISPLAY %d", n);
        for (o = D->plots; o; o = o->next)
            if (!strcmp(o->name, p->name)) break;
        if (!o) break;
        n++;
    }
    p->type = PT_RECT;
    p->autoscale = 1;
    p->msel = -1;
    p->xmin = 0; p->xmax = 1; p->ymin = 0; p->ymax = 1;
    p->gx = 40 + 30 * (n % 6); p->gy = 60 + 30 * (n % 6);
    p->gw = 520; p->gh = 400;
    for (pp = &D->plots; *pp; pp = &(*pp)->next)
        ;
    *pp = p;
    return p;
}

void plot_free(Plot *d)
{
    Plot **pp;
    for (pp = &D->plots; *pp; pp = &(*pp)->next)
        if (*pp == d) { *pp = d->next; break; }
    free(d);
}

static void free_comps_wires(void)
{
    while (D->comps) comp_delete(D->comps);
    while (D->wires) wire_delete(D->wires);
}

/* free the components and wires of D (used for sub-designs) */
void design_free_lists(void)
{
    free_comps_wires();
}

void design_clear(void)
{
    free_comps_wires();
    while (D->plots) {
        Plot *p = D->plots;
        if (p->win) plot_close(p);   /* plot_close frees */
        else plot_free(p);
    }
    D->filename[0] = 0;
    strcpy(D->title, "untitled");
    D->modified = 0;
    D->ndatafile = 0;
    undo_reset();
}

void design_new(void)
{
    design_clear();
}

void design_modified(void)
{
    D->modified = 1;
    schem_set_annotate(-1);     /* invalidate DC annotation */
    update_title();
}

/* --------------------------------------------------------------- */
/* serialisation                                                   */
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

char *design_serialize(int with_displays)
{
    SBuf b = { NULL, 0, 0 };
    Comp *c;
    Wire *w;
    Plot *p;
    int i;

    sb_add(&b, "XMDS 1\n");
    if (with_displays) {
        int x, y, wd, ht;
        sb_add(&b, "TITLE %s\n", D->title);
        if (schem_win()) {
            mdi_geometry(schem_win(), &x, &y, &wd, &ht);
            sb_add(&b, "PAGE %d %d %d %d\n", x, y, wd, ht);
        }
        {
            /* data files next to the design are stored relative to it */
            Dataset *ds;
            char dir[PATH_MAX] = "", tmp[1100];
            const char *sl = strrchr(D->filename, '/');
            size_t dl;
            if (sl) snprintf(tmp, sizeof tmp, "%.*s", (int)(sl - D->filename),
                             D->filename);
            else strcpy(tmp, ".");
            if (!realpath(tmp, dir)) dir[0] = 0;
            dl = strlen(dir);
            for (ds = datasets; ds; ds = ds->next) {
                const char *src = ds->source;
                if (!ds->imported) continue;
                if (dl && !strncmp(src, dir, dl) && src[dl] == '/' &&
                    !strchr(src + dl + 1, '/'))
                    src += dl + 1;
                sb_add(&b, "DATAFILE %s\n", src);
            }
            for (i = 0; i < D->ndatafile; i++)   /* not found at load */
                sb_add(&b, "DATAFILE %s\n", D->datafile[i]);
        }
    }
    for (c = D->comps; c; c = c->next) {
        sb_add(&b, "COMP %s %s %d %d %d %d\n", c->def->name, c->name,
               c->x, c->y, c->rot, c->mir);
        for (i = 0; i < c->def->nparams; i++)
            sb_add(&b, "P %s %s\n", c->def->params[i].name, c->val[i]);
        if (c->disabled) sb_add(&b, c->disabled == 2 ? "OFF short\n" : "OFF\n");
    }
    for (w = D->wires; w; w = w->next)
        sb_add(&b, "WIRE %d %d %d %d\n", w->x1, w->y1, w->x2, w->y2);
    if (with_displays) {
        for (p = D->plots; p; p = p->next) {
            if (p->win) mdi_geometry(p->win, &p->gx, &p->gy, &p->gw, &p->gh);
            sb_add(&b, "DISPLAY %d %d %.9g %.9g %.9g %.9g %d %d %d %d %d %s\n",
                   (int)p->type, p->autoscale, p->xmin, p->xmax, p->ymin,
                   p->ymax, p->xlog, p->gx, p->gy, p->gw, p->gh, p->name);
            sb_add(&b, "DS %s\n", p->dataset);
            if (p->swr > 0) sb_add(&b, "SWR %.9g\n", p->swr);
            for (i = 0; i < p->ntrace; i++)
                sb_add(&b, "TRACE %s\n", p->trace[i]);
            sb_add(&b, "ENDDISPLAY\n");
        }
    }
    sb_add(&b, "END\n");
    return b.s;
}

static char *rest_of(char *line, int nwords)
{
    /* return pointer after nwords whitespace separated words */
    char *p = line;
    int k;
    for (k = 0; k < nwords; k++) {
        while (*p && isspace((unsigned char)*p)) p++;
        while (*p && !isspace((unsigned char)*p)) p++;
    }
    if (*p == ' ' || *p == '\t') p++;
    return p;
}

int design_parse(const char *buf, int with_displays, char *err, int errlen)
{
    char *copy = xstrdup(buf), *line, *save = NULL;
    Comp *cur = NULL;
    Plot *pl = NULL;
    int lineno = 0, ok = 0;

    free_comps_wires();
    if (with_displays) {
        while (D->plots) {
            Plot *p = D->plots;
            if (p->win) plot_close(p); else plot_free(p);
        }
        D->page_gw = 0;
        D->ndatafile = 0;
    }
    for (line = strtok_r(copy, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
        char kw[32], a[64], b[64];
        int x, y, r, m;
        size_t L = strlen(line);
        lineno++;
        if (L && line[L - 1] == '\r') line[L - 1] = 0;
        if (sscanf(line, "%31s", kw) != 1 || kw[0] == '#') continue;
        if (!strcmp(kw, "XMDS")) { ok = 1; continue; }
        if (!ok) {
            snprintf(err, errlen, "not an xMDS design file");
            free(copy);
            return 0;
        }
        if (!strcmp(kw, "TITLE")) {
            if (with_displays) strlcpy0(D->title, rest_of(line, 1), sizeof D->title);
        } else if (!strcmp(kw, "DATAFILE")) {
            if (with_displays && D->ndatafile < MAXDATAFILE)
                strlcpy0(D->datafile[D->ndatafile++], rest_of(line, 1),
                         sizeof D->datafile[0]);
        } else if (!strcmp(kw, "PAGE")) {
            if (with_displays)
                sscanf(line, "%*s %d %d %d %d", &D->page_gx, &D->page_gy,
                       &D->page_gw, &D->page_gh);
        } else if (!strcmp(kw, "COMP")) {
            const CompDef *def;
            if (sscanf(line, "%*s %63s %63s %d %d %d %d", a, b, &x, &y, &r, &m)
                != 6) {
                snprintf(err, errlen, "line %d: bad COMP", lineno);
                continue;
            }
            def = complib_find(a);
            if (!def) {
                snprintf(err, errlen, "line %d: unknown component %s",
                         lineno, a);
                cur = NULL;
                continue;
            }
            cur = comp_new(def, x, y);
            strlcpy0(cur->name, b, NAMELEN);
            cur->rot = r & 3;
            cur->mir = m ? 1 : 0;
        } else if (!strcmp(kw, "OFF")) {
            if (cur) cur->disabled = strstr(line, "short") ? 2 : 1;
        } else if (!strcmp(kw, "P")) {
            if (cur && sscanf(line, "%*s %63s", a) == 1)
                comp_set_param(cur, a, rest_of(line, 2));
        } else if (!strcmp(kw, "WIRE")) {
            int x2, y2;
            if (sscanf(line, "%*s %d %d %d %d", &x, &y, &x2, &y2) == 4)
                wire_new(x, y, x2, y2);
        } else if (!strcmp(kw, "DISPLAY") && with_displays) {
            int t, au, xl, gx, gy, gw, gh;
            double x0, x1, y0, y1;
            pl = plot_new();
            if (sscanf(line, "%*s %d %d %lf %lf %lf %lf %d %d %d %d %d",
                       &t, &au, &x0, &x1, &y0, &y1, &xl, &gx, &gy, &gw, &gh)
                == 11) {
                pl->type = (PlotType)t;
                pl->autoscale = au;
                pl->xmin = x0; pl->xmax = x1; pl->ymin = y0; pl->ymax = y1;
                pl->xlog = xl;
                pl->gx = gx; pl->gy = gy; pl->gw = gw; pl->gh = gh;
                strlcpy0(pl->name, rest_of(line, 12), NAMELEN);
            }
        } else if (!strcmp(kw, "DS") && pl) {
            strlcpy0(pl->dataset, rest_of(line, 1), NAMELEN);
        } else if (!strcmp(kw, "TRACE") && pl) {
            if (pl->ntrace < MAXTRACE)
                strlcpy0(pl->trace[pl->ntrace++], rest_of(line, 1), EXPRLEN);
        } else if (!strcmp(kw, "SWR") && pl) {
            pl->swr = atof(rest_of(line, 1));
        } else if (!strcmp(kw, "ENDDISPLAY")) {
            pl = NULL;
        }
    }
    free(copy);
    if (!ok) {
        snprintf(err, errlen, "not an xMDS design file");
        return 0;
    }
    return 1;
}

/* a simulation controller that is not switched off */
int comp_active_sim(const Comp *c)
{
    return c->def->kind == CK_SIM && !c->disabled;
}

int design_save(const char *fname)
{
    char *s = design_serialize(1);
    FILE *f = fopen(fname, "w");
    if (!f) { free(s); return 0; }
    fputs(s, f);
    free(s);
    if (fclose(f) != 0) return 0;
    strlcpy0(D->filename, fname, sizeof D->filename);
    D->modified = 0;
    return 1;
}

int design_load(const char *fname)
{
    FILE *f = fopen(fname, "r");
    char *buf, err[256] = "";
    long n;
    int ok;
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc(n + 1);
    n = (long)fread(buf, 1, n, f);
    buf[n] = 0;
    fclose(f);
    strcpy(D->title, "untitled");
    ok = design_parse(buf, 1, err, sizeof err);
    free(buf);
    if (!ok) return 0;
    if (err[0]) status("warning: %s", err);
    strlcpy0(D->filename, fname, sizeof D->filename);
    hier_resolve_all();             /* SUB pins from their sub-designs */
    D->modified = 0;
    undo_reset();
    return 1;
}

/* --------------------------------------------------------------- */
/* undo / redo (snapshot based)                                     */
/* --------------------------------------------------------------- */
static void stack_push(char **st, int *n, char *s)
{
    if (*n == MAXUNDO) {
        free(st[0]);
        memmove(st, st + 1, (MAXUNDO - 1) * sizeof *st);
        (*n)--;
    }
    st[(*n)++] = s;
}

void undo_reset(void)
{
    while (nundo) free(undo_stack[--nundo]);
    while (nredo) free(redo_stack[--nredo]);
}

void undo_push(void)
{
    stack_push(undo_stack, &nundo, design_serialize(0));
    while (nredo) free(redo_stack[--nredo]);
}

static void restore(char *s)
{
    char err[128];
    design_parse(s, 0, err, sizeof err);
    hier_resolve_all();
    free(s);
    design_modified();
    schem_redraw();
}

void undo_undo(void)
{
    if (!nundo) { status("nothing to undo"); return; }
    stack_push(redo_stack, &nredo, design_serialize(0));
    restore(undo_stack[--nundo]);
    status("undo");
}

void undo_redo(void)
{
    if (!nredo) { status("nothing to redo"); return; }
    stack_push(undo_stack, &nundo, design_serialize(0));
    restore(redo_stack[--nredo]);
    status("redo");
}
