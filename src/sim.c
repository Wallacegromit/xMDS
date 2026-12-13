/*
 * xMDS - sim.c : run ngspice in batch mode (asynchronously, the GUI
 *                stays alive) and read back the ASCII raw files.
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include "xmds.h"

Dataset *datasets;

static char   tmpdir[512];
static char   ngspice_path[512] = "ngspice";
static int    debug_on;                 /* keep every temporary file     */
static int    cores;                    /* parallel ngspice runs, 0 = all */
static int    threads;                  /* OpenMP threads, 0 = ngspice's  */
static pid_t  child = -1;
static int    child_fd = -1;
static XtInputId input_id;
static char  *logbuf;
static size_t loglen, logcap;

const char *sim_tmpdir(void) { return tmpdir; }
const char *sim_log(void) { return logbuf ? logbuf : ""; }
const char *sim_ngspice_path(void) { return ngspice_path; }
int sim_running(void) { return child > 0; }
int sim_debug(void) { return debug_on; }
int sim_cores(void) { return cores; }
int sim_threads(void) { return threads; }

void sim_set_debug(int on) { debug_on = on ? 1 : 0; }
void sim_set_cores(int n) { cores = n > 0 ? n : 0; }
void sim_set_threads(int n) { threads = n > 0 ? n : 0; }

/* a positive integer in the environment, 0 when absent or unusable */
static int env_num(const char *name)
{
    const char *s = getenv(name);
    int n;
    if (!s || !*s) return 0;
    n = atoi(s);
    return n > 0 ? n : 0;
}

/* XMDS_DEBUG=1 (yes, on, true...) switches the debug mode on */
static int env_flag(const char *name)
{
    const char *s = getenv(name);
    if (!s || !*s) return 0;
    if (!strcmp(s, "0") || !strcasecmp(s, "no") || !strcasecmp(s, "off") ||
        !strcasecmp(s, "false"))
        return 0;
    return 1;
}

/* read the environment: also done for the command line modes, which do
   not call sim_init() */
void sim_env_init(void)
{
    static int done;
    if (done) return;
    done = 1;
    debug_on = env_flag("XMDS_DEBUG");
    cores = env_num("XMDS_CORES");
    threads = env_num("XMDS_THREADS");
}

void sim_set_ngspice_path(const char *p)
{
    if (p && *p) strlcpy0(ngspice_path, p, sizeof ngspice_path);
}

static void log_add(const char *s, size_t n)
{
    if (loglen + n + 1 > logcap) {
        logcap = (loglen + n + 1) * 2;
        logbuf = realloc(logbuf, logcap);
    }
    memcpy(logbuf + loglen, s, n);
    loglen += n;
    logbuf[loglen] = 0;
}

static void log_clear(void)
{
    loglen = 0;
    if (logbuf) logbuf[0] = 0;
}

void sim_init(void)
{
    const char *t = getenv("TMPDIR"), *ng = getenv("XMDS_NGSPICE");
    sim_env_init();
    if (!t || !*t) t = "/tmp";
    snprintf(tmpdir, sizeof tmpdir, "%s/xmds-XXXXXX", t);
    if (!mkdtemp(tmpdir)) {
        snprintf(tmpdir, sizeof tmpdir, "/tmp/xmds-%d", (int)getpid());
        mkdir(tmpdir, 0700);
    }
    if (ng && *ng) sim_set_ngspice_path(ng);
}

void sim_cleanup(void)
{
    DIR *d;
    struct dirent *e;
    optim_cleanup();
    monte_cleanup();
    if (child > 0) { kill(child, SIGKILL); waitpid(child, NULL, 0); }
    if (!tmpdir[0]) return;
    /* debug mode: every intermediate file is kept for inspection */
    if (debug_on) {
        fprintf(stderr, "xmds: debug mode: temporary files kept in %s\n",
                tmpdir);
        return;
    }
    d = opendir(tmpdir);
    if (d) {
        while ((e = readdir(d))) {
            char p[1024];
            if (e->d_name[0] == '.') continue;
            snprintf(p, sizeof p, "%s/%s", tmpdir, e->d_name);
            unlink(p);
        }
        closedir(d);
    }
    rmdir(tmpdir);
}

/* --------------------------------------------------------------- */
void dataset_free(Dataset *ds)
{
    int i;
    for (i = 0; i < ds->nvars; i++) {
        free(ds->vname[i]);
        free(ds->re[i]);
        free(ds->im[i]);
    }
    free(ds->vname);
    free(ds->re);
    free(ds->im);
    for (i = 0; i < ds->nmc; i++)
        if (ds->mc[i]) dataset_free(ds->mc[i]);
    free(ds->mc);
    free(ds->mcpass);
    free(ds->sweepval);
    free(ds->sweepval2);
    free(ds);
}

/* remove simulation results, keep imported data files */
void sim_clear_results(void)
{
    Dataset **pp = &datasets;
    while (*pp) {
        Dataset *d = *pp;
        if (d->imported) { pp = &d->next; continue; }
        *pp = d->next;
        dataset_free(d);
    }
}

void sim_clear_all(void)
{
    while (datasets) {
        Dataset *n = datasets->next;
        dataset_free(datasets);
        datasets = n;
    }
}

void dataset_remove(Dataset *ds)
{
    Dataset **pp;
    for (pp = &datasets; *pp; pp = &(*pp)->next)
        if (*pp == ds) { *pp = ds->next; dataset_free(ds); return; }
}

Dataset *dataset_find(const char *name)
{
    Dataset *d;
    for (d = datasets; d; d = d->next)
        if (!strcasecmp(d->name, name)) return d;
    return NULL;
}

int dataset_var(const Dataset *ds, const char *name)
{
    int i;
    for (i = 0; i < ds->nvars; i++)
        if (!strcasecmp(ds->vname[i], name)) return i;
    return -1;
}

void dataset_append(Dataset *ds)
{
    Dataset **pp;
    for (pp = &datasets; *pp; pp = &(*pp)->next)
        ;
    *pp = ds;
}

/* parse an ngspice ASCII raw file (first plot only) */
Dataset *sim_raw_read(const char *fname, const char *dsname)
{
    FILE *f = fopen(fname, "r");
    char line[1024];
    Dataset *ds;
    int nv = 0, np = 0, i, p, cplx = 0;

    if (!f) return NULL;
    ds = calloc(1, sizeof *ds);
    strlcpy0(ds->name, dsname, NAMELEN);
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "Plotname:", 9)) {
            char *s = line + 9;
            while (*s == ' ') s++;
            s[strcspn(s, "\r\n")] = 0;
            strlcpy0(ds->plotname, s, sizeof ds->plotname);
        } else if (!strncmp(line, "Flags:", 6)) {
            cplx = strstr(line, "complex") != NULL;
        } else if (!strncmp(line, "No. Variables:", 14)) {
            nv = atoi(line + 14);
        } else if (!strncmp(line, "No. Points:", 11)) {
            np = atoi(line + 11);
        } else if (!strncmp(line, "Variables:", 10)) {
            if (nv <= 0 || np < 0) break;
            ds->nvars = nv;
            ds->npts = np;
            ds->complex = cplx;
            ds->vname = calloc(nv, sizeof(char *));
            ds->re = calloc(nv, sizeof(double *));
            ds->im = calloc(nv, sizeof(double *));
            for (i = 0; i < nv; i++) {
                char nm[256] = "";
                int idx;
                if (!fgets(line, sizeof line, f)) break;
                sscanf(line, "%d %255s", &idx, nm);
                ds->vname[i] = xstrdup(nm);
                ds->re[i] = calloc(np ? np : 1, sizeof(double));
                ds->im[i] = calloc(np ? np : 1, sizeof(double));
            }
        } else if (!strncmp(line, "Values:", 7) && ds->nvars) {
            for (p = 0; p < np; p++) {
                for (i = 0; i < nv; i++) {
                    char *s, *e;
                    if (fscanf(f, "%1023s", line) != 1) goto done;
                    s = line;
                    if (i == 0) {
                        /* point index precedes first value */
                        if (fscanf(f, "%1023s", line) != 1) goto done;
                        s = line;
                    }
                    ds->re[i][p] = strtod(s, &e);
                    if (*e == ',') ds->im[i][p] = strtod(e + 1, NULL);
                }
            }
            break;
        } else if (!strncmp(line, "Binary:", 7)) {
            break;  /* not supported, we force ascii */
        }
    }
done:
    fclose(f);
    if (!ds->nvars) { dataset_free(ds); return NULL; }
    {
        const char *pn = ds->plotname;
        if (!strncasecmp(pn, "Operating", 9)) strcpy(ds->analysis, "op");
        else if (!strncasecmp(pn, "DC", 2)) strcpy(ds->analysis, "dc");
        else if (!strncasecmp(pn, "AC", 2)) strcpy(ds->analysis, "ac");
        else if (!strncasecmp(pn, "Trans", 5)) strcpy(ds->analysis, "tran");
        else if (!strncasecmp(pn, "SP", 2)) strcpy(ds->analysis, "sp");
        else strcpy(ds->analysis, "?");
    }
    return ds;
}

/* --------------------------------------------------------------- */
static void sim_finished(int wstatus)
{
    Comp *c;
    int nloaded = 0, nmissing = 0;
    char missing[256] = "";
    char dbg[512] = "";

    if (debug_on) snprintf(dbg, sizeof dbg, "; debug: files in %.450s", tmpdir);
    sim_clear_results();
    for (c = D->comps; c; c = c->next) {
        char fn[1024];
        Dataset *ds;
        if (!comp_active_sim(c)) continue;
        snprintf(fn, sizeof fn, "%s/%s.raw", tmpdir, c->name);
        ds = sim_raw_read(fn, c->name);
        if (ds) {
            dataset_append(ds);
            nloaded++;
            if (!debug_on) unlink(fn);      /* debug: keep the raw file */
        } else {
            nmissing++;
            if (strlen(missing) < 200) {
                strcat(missing, " ");
                strcat(missing, c->name);
            }
        }
    }
    busy_cursor(0);
    if (WIFEXITED(wstatus) && WEXITSTATUS(wstatus) == 127) {
        dlg_error("could not execute ngspice.\n"
                  "Set the path with SET > ngspice Path, or the\n"
                  "XMDS_NGSPICE environment variable.");
        status("simulation failed");
    } else if (nmissing) {
        status("simulation finished with errors (missing:%s)%s", missing,
               dbg);
        textwin_show("log", "SIMULATION LOG", sim_log());
    } else {
        if (netlist_warning[0])
            status("simulation finished: %d dataset(s); %s%s", nloaded,
                   netlist_warning, dbg);
        else
            status("simulation finished: %d dataset(s)%s", nloaded, dbg);
    }
    if (dataset_find("OP1") || nloaded) {
        Dataset *d;
        for (d = datasets; d; d = d->next)
            if (!strcmp(d->analysis, "op")) { schem_set_annotate(2); break; }
    }
    textwin_show("log?", NULL, sim_log());   /* refresh if open */
    if (nloaded) results_save();
    plots_redraw_all();
    schem_redraw();
}

static void child_input(XtPointer cd, int *fd, XtInputId *id)
{
    char buf[4096];
    int myfd = *fd;          /* fd/id point into Xt's input record, */
    XtInputId myid = *id;    /* which XtRemoveInput() frees          */
    ssize_t n = read(myfd, buf, sizeof buf);
    (void)cd;
    if (n > 0) { log_add(buf, (size_t)n); return; }
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
    {
        int st = 0;
        XtRemoveInput(myid);
        close(myfd);
        child_fd = -1;
        if (child > 0) waitpid(child, &st, 0);
        child = -1;
        sim_finished(st);
    }
}

void sim_run(void)
{
    char err[256], fn[1024];
    char *net, *p;
    FILE *f;
    int pfd[2], nport = 0;

    if (child > 0) { status("a simulation is already running"); return; }
    if (monte_running()) {
        status("a Monte Carlo analysis is running (PERFORM > Stop Monte Carlo)");
        return;
    }
    net = netlist_generate(tmpdir, err, sizeof err);
    if (err[0]) {
        dlg_error(err);
        free(net);
        return;
    }
    snprintf(fn, sizeof fn, "%s/netlist.cir", tmpdir);
    f = fopen(fn, "w");
    if (!f) { dlg_error("cannot write netlist in temporary directory"); free(net); return; }
    fputs(net, f);
    fclose(f);
    textwin_show("netlist?", NULL, net);
    results_mark();
    /* ngspice's S-parameter run time grows roughly as (ports)! */
    if (strstr(net, "\nsp "))
        for (p = net; (p = strstr(p, " portnum ")) != NULL; p++) nport++;
    free(net);

    if (pipe(pfd) < 0) { dlg_error("pipe() failed"); return; }
    log_clear();
    child = fork();
    if (child < 0) { dlg_error("fork() failed"); close(pfd[0]); close(pfd[1]); return; }
    if (child == 0) {
        int devnull = open("/dev/null", O_RDONLY);
        if (devnull >= 0) { dup2(devnull, 0); close(devnull); }
        dup2(pfd[1], 1);
        dup2(pfd[1], 2);
        close(pfd[0]);
        close(pfd[1]);
        if (chdir(tmpdir) != 0) _exit(126);
        execlp(ngspice_path, ngspice_path, "-b", "netlist.cir", (char *)NULL);
        fprintf(stderr, "cannot execute %s: %s\n", ngspice_path, strerror(errno));
        _exit(127);
    }
    close(pfd[1]);
    child_fd = pfd[0];
    input_id = XtAppAddInput(app, child_fd, (XtPointer)XtInputReadMask,
                             child_input, NULL);
    busy_cursor(1);
    if (nport > 6)
        status("simulating with %s ... (%d ports: the S-parameter "
               "analysis of ngspice is slow above 6 ports)", ngspice_path, nport);
    else
        status("simulating with %s ...", ngspice_path);
}

void sim_stop(void)
{
    if (child > 0) {
        kill(child, SIGTERM);
        status("simulation aborted");
    } else
        status("no simulation running");
}

/* --------------------------------------------------------------- */
/* synchronous run for the optimizer (no GUI): netlist into dir,   */
/* ngspice -b, then the raw files of every controller are loaded.  */
/* Returns the number of datasets, 0 with err set on failure.      */
int sim_run_batch(const char *dir, char *err, int errlen)
{
    char fn[1024], e2[256];
    char *net;
    FILE *f;
    Comp *c;
    pid_t pid;
    int st = 0, n = 0;

    err[0] = 0;
    net = netlist_generate(dir, e2, sizeof e2);
    if (e2[0]) { snprintf(err, errlen, "%s", e2); free(net); return 0; }
    snprintf(fn, sizeof fn, "%s/netlist.cir", dir);
    f = fopen(fn, "w");
    if (!f) { snprintf(err, errlen, "cannot write %s", fn); free(net); return 0; }
    fputs(net, f);
    fclose(f);
    free(net);
    for (c = D->comps; c; c = c->next)
        if (comp_active_sim(c)) {
            snprintf(fn, sizeof fn, "%s/%s.raw", dir, c->name);
            unlink(fn);
        }
    pid = fork();
    if (pid < 0) { snprintf(err, errlen, "fork() failed"); return 0; }
    if (pid == 0) {
        int fd = open("/dev/null", O_RDONLY);
        if (fd >= 0) { dup2(fd, 0); close(fd); }
        snprintf(fn, sizeof fn, "%s/ngspice.log", dir);
        fd = open(fn, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        if (fd >= 0) { dup2(fd, 1); dup2(fd, 2); close(fd); }
        if (chdir(dir) != 0) _exit(126);
        execlp(ngspice_path, ngspice_path, "-b", "netlist.cir", (char *)NULL);
        _exit(127);
    }
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR)
        ;
    if (WIFEXITED(st) && WEXITSTATUS(st) == 127) {
        snprintf(err, errlen, "could not execute %s", ngspice_path);
        return 0;
    }
    sim_clear_results();
    for (c = D->comps; c; c = c->next) {
        Dataset *ds;
        if (!comp_active_sim(c)) continue;
        snprintf(fn, sizeof fn, "%s/%s.raw", dir, c->name);
        ds = sim_raw_read(fn, c->name);
        if (ds) { dataset_append(ds); n++; }
        else if (!err[0])
            snprintf(err, errlen, "%s: no results (see %s/ngspice.log)",
                     c->name, dir);
    }
    return err[0] ? 0 : n;
}
