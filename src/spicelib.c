/*
 * xMDS - spicelib.c : scan a SPICE model file for the .model cards and
 *                     .subckt definitions it offers, so that a device
 *                     (DIODE, NPN, PNP, NMOS, PMOS, MESFET) can use a
 *                     vendor model instead of its built-in parameters.
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include "xmds.h"

/* read one logical line: joins '+' continuation lines, drops comments */
static int logical_line(FILE *f, char *buf, int len, char *peek, int *have_peek)
{
    char line[4096];
    int n = 0, got = 0;
    buf[0] = 0;
    for (;;) {
        char *s, *c;
        if (*have_peek) { strlcpy0(line, peek, sizeof line); *have_peek = 0; }
        else if (!fgets(line, sizeof line, f)) return got;
        line[strcspn(line, "\r\n")] = 0;
        for (s = line; isspace((unsigned char)*s); s++)
            ;
        if (*s == '*' || !*s) continue;
        if (*s == '+') {
            if (!got) continue;             /* stray continuation */
            s++;
        } else if (got) {                   /* start of the next line */
            strlcpy0(peek, line, 4096);
            *have_peek = 1;
            return 1;
        }
        if ((c = strchr(s, ';'))) *c = 0;   /* inline comments */
        if ((c = strstr(s, " $ "))) *c = 0;
        if (n + (int)strlen(s) + 2 < len) {
            if (n) buf[n++] = ' ';
            strcpy(buf + n, s);
            n += (int)strlen(s);
        }
        got = 1;
    }
}

static int is_kw(const char *s, const char *kw)
{
    size_t n = strlen(kw);
    return !strncasecmp(s, kw, n) && (isspace((unsigned char)s[n]) || !s[n]);
}

int spicelib_scan(const char *path, SpiceEntry *out, int max,
                  char *err, int errlen)
{
    FILE *f = fopen(path, "r");
    char buf[16384], peek[4096], section[64] = "";
    int have_peek = 0, n = 0, depth = 0;

    err[0] = 0;
    if (!f) { snprintf(err, errlen, "cannot open %s", path); return -1; }
    while (logical_line(f, buf, sizeof buf, peek, &have_peek)) {
        char *s = buf;
        while (isspace((unsigned char)*s)) s++;
        if (*s != '.') continue;
        if (is_kw(s, ".subckt")) {
            char *tok, *save = NULL;
            int k = 0, inparams = 0;
            depth++;
            if (depth > 1 || n >= max) continue;
            memset(&out[n], 0, sizeof out[n]);
            strcpy(out[n].type, "subckt");
            strlcpy0(out[n].section, section, sizeof out[n].section);
            for (tok = strtok_r(s, " \t(),", &save); tok;
                 tok = strtok_r(NULL, " \t(),", &save), k++) {
                if (k == 0) continue;
                if (k == 1) { strlcpy0(out[n].name, tok, sizeof out[n].name); continue; }
                if (!strcasecmp(tok, "params:")) { inparams = 1; continue; }
                if (strchr(tok, '=') || inparams) {
                    char nm[64];
                    size_t l = strcspn(tok, "=");
                    if (l >= sizeof nm) l = sizeof nm - 1;
                    memcpy(nm, tok, l);
                    nm[l] = 0;
                    if (*nm && strlen(out[n].params) + l + 2 < sizeof out[n].params) {
                        strcat(out[n].params, " ");
                        strcat(out[n].params, nm);
                    }
                    if (!strchr(tok, '=')) continue;
                    inparams = 1;
                    continue;
                }
                out[n].nnodes++;
            }
            if (out[n].name[0]) n++;
        } else if (is_kw(s, ".ends")) {
            if (depth > 0) depth--;
        } else if (is_kw(s, ".model") && depth == 0 && n < max) {
            char nm[64] = "", ty[64] = "";
            char *p = s + 6;
            int i;
            while (isspace((unsigned char)*p)) p++;
            for (i = 0; *p && !isspace((unsigned char)*p) && i < 63; p++) nm[i++] = *p;
            nm[i] = 0;
            while (isspace((unsigned char)*p)) p++;
            for (i = 0; *p && (isalnum((unsigned char)*p) || *p == '_') && i < 63; p++)
                ty[i++] = (char)tolower((unsigned char)*p);
            ty[i] = 0;
            if (!*nm || !*ty) continue;
            memset(&out[n], 0, sizeof out[n]);
            strlcpy0(out[n].name, nm, sizeof out[n].name);
            strlcpy0(out[n].type, ty, sizeof out[n].type);
            strlcpy0(out[n].section, section, sizeof out[n].section);
            n++;
        } else if (is_kw(s, ".lib")) {
            /* ".lib name" opens a section, ".lib file name" is a reference */
            char a[512] = "", b[512] = "";
            int k = sscanf(s + 4, "%511s %511s", a, b);
            if (k == 1) strlcpy0(section, a, sizeof section);
        } else if (is_kw(s, ".endl")) {
            section[0] = 0;
        }
    }
    fclose(f);
    return n;
}

/* can entry e be used by a device of definition d? */
int spicelib_compatible(const CompDef *d, const SpiceEntry *e)
{
    if (!strcmp(e->type, "subckt")) {
        /* same number of nodes, or a MOSFET with a 4th (bulk) node,
           which is tied to the source */
        if (e->nnodes == d->npins) return 1;
        return e->nnodes == 4 && d->npins == 3 && d->modtype &&
               strstr(d->modtype, "MOS") != NULL;
    }
    if (!d->modtype) return 0;
    if (!strcasecmp(d->modtype, "NMF"))
        return !strcmp(e->type, "nmf");
    return !strcasecmp(e->type, d->modtype);
}

/* pick the entry for a device: by name, or the only compatible one.
   Returns the index or -1 with a message in err. */
int spicelib_pick(const CompDef *d, const SpiceEntry *e, int n,
                  const char *name, char *err, int errlen)
{
    int i, found = -1, ncomp = 0;
    char nm[128], *sec;
    err[0] = 0;
    if (name && *name) {
        /* NAME@SECTION picks a model from one .lib section */
        strlcpy0(nm, name, sizeof nm);
        if ((sec = strchr(nm, '@'))) *sec++ = 0;
        for (i = 0; i < n; i++)
            if (!strcasecmp(e[i].name, nm) &&
                (!sec || !strcasecmp(e[i].section, sec))) {
                if (!spicelib_compatible(d, &e[i])) {
                    if (!strcmp(e[i].type, "subckt"))
                        snprintf(err, errlen, "subcircuit %s has %d node(s), "
                                 "%s needs %d", e[i].name, e[i].nnodes,
                                 d->name, d->npins);
                    else
                        snprintf(err, errlen, "model %s is of type %s, not %s",
                                 e[i].name, e[i].type, d->modtype);
                    return -1;
                }
                return i;
            }
        if (sec) snprintf(err, errlen, "no .model or .subckt named %s in "
                          "section %s of the file", nm, sec);
        else snprintf(err, errlen, "no .model or .subckt named %s in the file", nm);
        return -1;
    }
    for (i = 0; i < n; i++)
        if (spicelib_compatible(d, &e[i])) { if (found < 0) found = i; ncomp++; }
    if (ncomp == 1) return found;
    if (ncomp == 0) {
        snprintf(err, errlen, "the file has no %s model or subcircuit", d->name);
        return -1;
    }
    {
        int len = snprintf(err, errlen, "%d models fit, set Model to one of:", ncomp);
        for (i = 0; i < n && len < errlen - 40; i++)
            if (spicelib_compatible(d, &e[i]))
                len += snprintf(err + len, errlen - len, e[i].section[0] ?
                                " %s@%s" : " %s", e[i].name, e[i].section);
    }
    return -1;
}
