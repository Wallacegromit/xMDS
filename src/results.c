/*
 * xMDS - results.c : simulation results kept next to the design
 *
 * After every simulation (F5) and Monte Carlo analysis (F7) of a design
 * that has a file name, the simulated datasets are written to
 * <design>.res (lpf.dsn -> lpf.res); opening the design reads them back,
 * so the displays show the last results without simulating again.
 * Save As writes them under the new name; Clear Results deletes the
 * file. Imported data files are not in it: the design file lists them.
 *
 * The file carries a 64-bit fingerprint (FNV-1a) of the netlist that
 * produced the results, title line excluded. When the design is opened
 * the netlist is generated again and compared: a different fingerprint
 * means the circuit, a value, a controller or a file it reads has
 * changed since, and the status line says so (the results are still
 * shown).
 *
 * Format: text header lines, then for each dataset a header and its
 * values as raw doubles (re, then im if complex), and the same for each
 * Monte Carlo run. A check value (1234.5) after the first line rejects a
 * file written with another byte order.
 *
 *   XMDSRES 1
 *   <double 1234.5>
 *   hash <16 hex digits>
 *   date <time_t>
 *   report <bytes>\n<text>                 (Monte Carlo report, optional)
 *   sweep <var> <n>\n<n doubles>           (parameter sweep values)
 *   sweep2 <var2> <n1> <n2>\n<n doubles>   (its second variable)
 *   dataset <nvars> <npts> <complex> <nmc> <name> <analysis>\n
 *   plot <plotname>\n
 *   var <name>\n                           (nvars lines)
 *   <values>
 *   run <present> <pass> <nvars> <npts> <complex>\n  (nmc times)
 *   var lines, <values>
 *   end
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include "xmds.h"

#define RES_MCMAX (64L * 1024 * 1024)     /* bytes of Monte Carlo runs */

static unsigned long long cur_hash;      /* of the results in memory   */
static time_t cur_date;

/* --------------------------------------------------------------- */
static void res_path(const char *dsn, char *out, size_t n)
{
    size_t L = strlen(dsn);
    if (L > 4 && !strcmp(dsn + L - 4, ".dsn"))
        snprintf(out, n, "%.*s.res", (int)(L - 4), dsn);
    else
        snprintf(out, n, "%s.res", dsn);
}

/* fingerprint of the netlist of the design as it is now; 0 if it
   cannot be generated */
static unsigned long long netlist_hash(void)
{
    char err[256], warn[sizeof netlist_warning];
    char *net, *p;
    unsigned long long h = 1469598103934665603ULL;
    strlcpy0(warn, netlist_warning, sizeof warn);
    net = netlist_generate(".", err, sizeof err);
    strlcpy0(netlist_warning, warn, sizeof netlist_warning);
    if (!net || err[0]) { free(net); return 0; }
    p = strchr(net, '\n');                  /* the title line */
    for (p = p ? p + 1 : net; *p; p++) {
        h ^= (unsigned char)*p;
        h *= 1099511628211ULL;
    }
    free(net);
    return h ? h : 1;
}

/* the netlist that the coming results are made from */
void results_mark(void)
{
    cur_hash = netlist_hash();
    cur_date = time(NULL);
}

/* --------------------------------------------------------------- */
static void put_ds(FILE *f, const Dataset *d)
{
    int v;
    for (v = 0; v < d->nvars; v++)
        fprintf(f, "var %s\n", d->vname[v]);
    for (v = 0; v < d->nvars; v++)
        fwrite(d->re[v], sizeof(double), d->npts, f);
    if (d->complex)
        for (v = 0; v < d->nvars; v++)
            fwrite(d->im[v], sizeof(double), d->npts, f);
}

static long ds_bytes(const Dataset *d)
{
    return d ? (long)d->nvars * d->npts * sizeof(double) * (d->complex ? 2 : 1)
             : 0;
}

void results_save(void)
{
    char fn[1100], tmp[1200];
    const Dataset *d;
    FILE *f;
    double chk = 1234.5;
    const char *rep = monte_report();
    int n = 0, r;
    long mcbytes = 0;

    if (!D->filename[0]) return;
    for (d = datasets; d; d = d->next)
        if (!d->imported) {
            n++;
            for (r = 0; r < d->nmc; r++) mcbytes += ds_bytes(d->mc[r]);
        }
    res_path(D->filename, fn, sizeof fn);
    if (!n) return;
    snprintf(tmp, sizeof tmp, "%s.tmp", fn);
    f = fopen(tmp, "wb");
    if (!f) { status("cannot write %s", fn); return; }
    fprintf(f, "XMDSRES 1\n");
    fwrite(&chk, sizeof chk, 1, f);
    fprintf(f, "\nhash %016llx\ndate %ld\n", cur_hash, (long)cur_date);
    if (*rep && mcbytes) fprintf(f, "report %zu\n%s", strlen(rep), rep);
    for (d = datasets; d; d = d->next)
        if (!d->imported && d->sweep && d->nmc && mcbytes <= RES_MCMAX) {
            fprintf(f, "sweep %s %d\n", d->sweepvar, d->nmc);
            fwrite(d->sweepval, sizeof(double), d->nmc, f);
            fputc('\n', f);
            if (d->sweepval2) {
                fprintf(f, "sweep2 %s %d %d\n", d->sweepvar2, d->sweepn1,
                        d->sweepn2);
                fwrite(d->sweepval2, sizeof(double), d->nmc, f);
                fputc('\n', f);
            }
            break;
        }
    for (d = datasets; d; d = d->next) {
        int nmc = mcbytes <= RES_MCMAX ? d->nmc : 0;
        if (d->imported) continue;
        fprintf(f, "dataset %d %d %d %d %s %s\nplot %s\n", d->nvars,
                d->npts, d->complex, nmc, d->name,
                d->analysis[0] ? d->analysis : "?", d->plotname);
        put_ds(f, d);
        for (r = 0; r < nmc; r++) {
            const Dataset *m = d->mc[r];
            fprintf(f, "run %d %d %d %d %d\n", m != NULL,
                    d->mcpass ? d->mcpass[r] : 1, m ? m->nvars : 0,
                    m ? m->npts : 0, m ? m->complex : 0);
            if (m) put_ds(f, m);
        }
    }
    fprintf(f, "end\n");
    if (fclose(f) != 0 || rename(tmp, fn) != 0) {
        unlink(tmp);
        status("cannot write %s", fn);
    }
}

/* Clear Results: the results file goes too */
void results_forget(void)
{
    char fn[1100];
    cur_hash = 0;
    if (!D->filename[0]) return;
    res_path(D->filename, fn, sizeof fn);
    unlink(fn);
}

/* --------------------------------------------------------------- */
static int get_line(FILE *f, char *buf, int n)
{
    if (!fgets(buf, n, f)) return 0;
    buf[strcspn(buf, "\n")] = 0;
    return 1;
}

static Dataset *get_ds(FILE *f, int nv, int np, int cplx, const char *name)
{
    Dataset *d;
    char line[512];
    int v;
    if (nv < 1 || nv > 100000 || np < 0 || np > 100000000) return NULL;
    d = calloc(1, sizeof *d);
    strlcpy0(d->name, name, NAMELEN);
    d->nvars = nv;
    d->npts = np;
    d->complex = cplx;
    d->vname = calloc(nv, sizeof(char *));
    d->re = calloc(nv, sizeof(double *));
    d->im = calloc(nv, sizeof(double *));
    for (v = 0; v < nv; v++) {
        d->re[v] = calloc(np ? np : 1, sizeof(double));
        d->im[v] = calloc(np ? np : 1, sizeof(double));
    }
    for (v = 0; v < nv; v++) {
        if (!get_line(f, line, sizeof line) || strncmp(line, "var ", 4))
            goto bad;
        d->vname[v] = xstrdup(line + 4);
    }
    for (v = 0; v < nv; v++)
        if (fread(d->re[v], sizeof(double), np, f) != (size_t)np) goto bad;
    if (cplx)
        for (v = 0; v < nv; v++)
            if (fread(d->im[v], sizeof(double), np, f) != (size_t)np) goto bad;
    return d;
bad:
    for (v = 0; v < nv; v++)
        if (!d->vname[v]) d->vname[v] = xstrdup("?");
    dataset_free(d);
    return NULL;
}

/* after a design is opened: its results, if any. Returns the number of
   datasets read. */
int results_load(void)
{
    char fn[1100], line[1024], when[64];
    FILE *f;
    double chk = 0;
    unsigned long long h = 0;
    long date = 0;
    int n = 0, ok = 1, haveop = 0;
    Dataset *list = NULL, **tail = &list;
    char *rep = NULL, swvar[NAMELEN] = "", swvar2[NAMELEN] = "";
    double *swval = NULL, *swval2 = NULL;
    int nsw = 0, sw1 = 0, sw2 = 0;

    cur_hash = 0;
    if (!D->filename[0]) return 0;
    res_path(D->filename, fn, sizeof fn);
    f = fopen(fn, "rb");
    if (!f) return 0;
    if (!get_line(f, line, sizeof line) || strcmp(line, "XMDSRES 1") ||
        fread(&chk, sizeof chk, 1, f) != 1 || chk != 1234.5) {
        fclose(f);
        status("%s: not a results file of this xMDS, ignored", fn);
        return 0;
    }
    get_line(f, line, sizeof line);         /* end of the check line */
    while (ok && get_line(f, line, sizeof line)) {
        int nv, np, cx, nmc, r;
        char name[NAMELEN], an[16];
        if (!strncmp(line, "hash ", 5)) h = strtoull(line + 5, NULL, 16);
        else if (!strncmp(line, "date ", 5)) date = atol(line + 5);
        else if (!strncmp(line, "report ", 7)) {
            size_t L = (size_t)atol(line + 7);
            if (L > 10000000) { ok = 0; break; }
            free(rep);
            rep = malloc(L + 1);
            if (fread(rep, 1, L, f) != L) { ok = 0; break; }
            rep[L] = 0;
        } else if (!strncmp(line, "sweep ", 6)) {
            if (sscanf(line, "sweep %31s %d", swvar, &nsw) != 2 || nsw < 1 ||
                nsw > 100000) { ok = 0; break; }
            free(swval);
            swval = malloc(sizeof(double) * nsw);
            if (fread(swval, sizeof(double), nsw, f) != (size_t)nsw) {
                ok = 0;
                break;
            }
            get_line(f, line, sizeof line);     /* end of the values */
        } else if (!strncmp(line, "sweep2 ", 7)) {
            if (sscanf(line, "sweep2 %31s %d %d", swvar2, &sw1, &sw2) != 3 ||
                sw1 < 1 || sw2 < 1 || (long)sw1 * sw2 != nsw) {
                ok = 0;
                break;
            }
            free(swval2);
            swval2 = malloc(sizeof(double) * nsw);
            if (fread(swval2, sizeof(double), nsw, f) != (size_t)nsw) {
                ok = 0;
                break;
            }
            get_line(f, line, sizeof line);
        } else if (sscanf(line, "dataset %d %d %d %d %31s %15s", &nv, &np,
                          &cx, &nmc, name, an) == 6) {
            Dataset *d;
            char pl[256] = "";
            if (!get_line(f, pl, sizeof pl) || strncmp(pl, "plot ", 5)) {
                ok = 0;
                break;
            }
            d = get_ds(f, nv, np, cx, name);
            if (!d) { ok = 0; break; }
            strlcpy0(d->plotname, pl + 5, sizeof d->plotname);
            strlcpy0(d->analysis, an, sizeof d->analysis);
            if (!strcmp(an, "op")) haveop = 1;
            *tail = d;
            tail = &d->next;
            n++;
            if (nmc > 0 && nmc <= 100000) {
                d->nmc = nmc;
                d->mc = calloc(nmc, sizeof(Dataset *));
                d->mcpass = calloc(nmc, 1);
                for (r = 0; r < nmc; r++) {
                    int present, pass, mv, mp, mx;
                    if (!get_line(f, line, sizeof line) ||
                        sscanf(line, "run %d %d %d %d %d", &present, &pass,
                               &mv, &mp, &mx) != 5) { ok = 0; break; }
                    d->mcpass[r] = (signed char)pass;
                    if (!present) continue;
                    d->mc[r] = get_ds(f, mv, mp, mx, name);
                    if (!d->mc[r]) { ok = 0; break; }
                    strlcpy0(d->mc[r]->analysis, an, sizeof d->mc[r]->analysis);
                }
            }
        } else if (!strcmp(line, "end"))
            break;
        else
            ok = 0;
    }
    fclose(f);
    if (!ok) {
        Dataset *d, *nx;
        for (d = list; d; d = nx) { nx = d->next; dataset_free(d); }
        free(rep);
        free(swval);
        free(swval2);
        status("%s is damaged, ignored: simulate again (F5)", fn);
        return 0;
    }
    if (!n) { free(rep); free(swval); free(swval2); return 0; }
    {
        Dataset *d, *nx;
        for (d = list; d; d = nx) {
            nx = d->next;
            d->next = NULL;
            if (swval && d->nmc == nsw) {
                d->sweep = 1;
                strlcpy0(d->sweepvar, swvar, NAMELEN);
                d->sweepval = malloc(sizeof(double) * nsw);
                memcpy(d->sweepval, swval, sizeof(double) * nsw);
                d->sweepn1 = nsw;
                d->sweepn2 = 1;
                if (swval2) {
                    strlcpy0(d->sweepvar2, swvar2, NAMELEN);
                    d->sweepval2 = malloc(sizeof(double) * nsw);
                    memcpy(d->sweepval2, swval2, sizeof(double) * nsw);
                    d->sweepn1 = sw1;
                    d->sweepn2 = sw2;
                }
            }
            dataset_append(d);
        }
    }
    free(swval);
    free(swval2);
    if (rep) { monte_set_report(rep); free(rep); }
    if (haveop) schem_set_annotate(2);
    cur_hash = h;
    cur_date = (time_t)date;
    {
        time_t t = (time_t)date;
        strftime(when, sizeof when, "%Y-%m-%d %H:%M", localtime(&t));
    }
    if (h && h == netlist_hash())
        status("results of %s loaded (%d dataset%s); F5 simulates again",
               when, n, n > 1 ? "s" : "");
    else
        status("results of %s loaded, but the design has changed since: "
               "press F5 to simulate again", when);
    return n;
}
