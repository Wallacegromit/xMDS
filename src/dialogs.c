/*
 * xMDS - dialogs.c : parameter editor, trace/axes setup, microstrip
 *                    calculator, part list, text windows, messages.
 */
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>
#include <sys/stat.h>
#include <unistd.h>
#include <limits.h>
#include <Xm/Xm.h>
#include <Xm/Form.h>
#include <Xm/RowColumn.h>
#include <Xm/Label.h>
#include <Xm/PushB.h>
#include <Xm/TextF.h>
#include <Xm/Text.h>
#include <Xm/List.h>
#include <Xm/ToggleB.h>
#include <Xm/MessageB.h>
#include <Xm/SelectioB.h>
#include <Xm/FileSB.h>
#include <Xm/Separator.h>
#include <Xm/DialogS.h>
#include "xmds.h"

/* ------------------------------------------------------------------ */
/* small helpers                                                      */
/* ------------------------------------------------------------------ */
static Widget mklabel(Widget parent, const char *name, const char *text)
{
    return XtVaCreateManagedWidget(name, xmLabelWidgetClass, parent,
                                   XmNalignment, XmALIGNMENT_BEGINNING,
                                   XtVaTypedArg, XmNlabelString, XmRString,
                                   text, (int)strlen(text) + 1, NULL);
}

static Widget mkbutton(Widget parent, const char *text, XtCallbackProc cb,
                       XtPointer data)
{
    Widget b = XtVaCreateManagedWidget("dlgButton", xmPushButtonWidgetClass,
                                       parent,
                                       XtVaTypedArg, XmNlabelString, XmRString,
                                       text, (int)strlen(text) + 1, NULL);
    if (cb) XtAddCallback(b, XmNactivateCallback, cb, data);
    return b;
}

static Widget form_dialog(const char *title)
{
    Widget d = XmCreateFormDialog(toplevel, "xmdsDialog", NULL, 0);
    XtVaSetValues(XtParent(d), XmNtitle, title, NULL);
    XtVaSetValues(d, XmNautoUnmanage, False, XmNmarginWidth, 8,
                  XmNmarginHeight, 8, XmNnoResize, False, NULL);
    return d;
}

/* a row: label | textfield | help, inside a vertical RowColumn */
static Widget field_row(Widget rc, const char *lab, const char *val,
                        const char *help, int lw, int tw)
{
    Widget f = XtVaCreateManagedWidget("row", xmFormWidgetClass, rc, NULL);
    Widget l = mklabel(f, "fieldLabel", lab), t;
    XtVaSetValues(l, XmNwidth, lw, XmNrecomputeSize, False,
                  XmNleftAttachment, XmATTACH_FORM,
                  XmNtopAttachment, XmATTACH_FORM,
                  XmNbottomAttachment, XmATTACH_FORM, NULL);
    t = XtVaCreateManagedWidget("field", xmTextFieldWidgetClass, f,
                                XmNwidth, tw, XmNvalue, val ? val : "",
                                XmNleftAttachment, XmATTACH_WIDGET,
                                XmNleftWidget, l, NULL);
    if (help && *help) {
        Widget h = mklabel(f, "fieldHelp", help);
        XtVaSetValues(h, XmNleftAttachment, XmATTACH_WIDGET, XmNleftWidget, t,
                      XmNleftOffset, 6, XmNtopAttachment, XmATTACH_FORM,
                      XmNbottomAttachment, XmATTACH_FORM, NULL);
    }
    return t;
}

static Widget button_row(Widget parent, Widget above)
{
    Widget sep = XtVaCreateManagedWidget("sep", xmSeparatorWidgetClass, parent,
                                         XmNtopAttachment, XmATTACH_WIDGET,
                                         XmNtopWidget, above, XmNtopOffset, 8,
                                         XmNleftAttachment, XmATTACH_FORM,
                                         XmNrightAttachment, XmATTACH_FORM,
                                         NULL);
    return XtVaCreateManagedWidget("buttons", xmRowColumnWidgetClass, parent,
                                   XmNorientation, XmHORIZONTAL,
                                   XmNpacking, XmPACK_COLUMN,
                                   XmNentryAlignment, XmALIGNMENT_CENTER,
                                   XmNtopAttachment, XmATTACH_WIDGET,
                                   XmNtopWidget, sep, XmNtopOffset, 6,
                                   XmNleftAttachment, XmATTACH_FORM,
                                   XmNrightAttachment, XmATTACH_FORM,
                                   XmNbottomAttachment, XmATTACH_FORM, NULL);
}

static void destroy_shell_cb(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cb;
    XtDestroyWidget(XtParent((Widget)cd));
}

/* ------------------------------------------------------------------ */
/* messages                                                           */
/* ------------------------------------------------------------------ */
static void msg_dialog(int type, const char *title, const char *msg)
{
    Widget d;
    XmString s = XmStringCreateLtoR((char *)msg, XmFONTLIST_DEFAULT_TAG);
    Arg a[2];
    XtSetArg(a[0], XmNmessageString, s);
    if (type == XmDIALOG_ERROR) d = XmCreateErrorDialog(toplevel, "errDlg", a, 1);
    else d = XmCreateInformationDialog(toplevel, "infoDlg", a, 1);
    XmStringFree(s);
    XtVaSetValues(XtParent(d), XmNtitle, title, NULL);
    XtUnmanageChild(XmMessageBoxGetChild(d, XmDIALOG_CANCEL_BUTTON));
    XtUnmanageChild(XmMessageBoxGetChild(d, XmDIALOG_HELP_BUTTON));
    XtAddCallback(d, XmNokCallback, destroy_shell_cb, d);
    XtManageChild(d);
}

void dlg_message(const char *title, const char *msg)
{
    msg_dialog(XmDIALOG_INFORMATION, title, msg);
}

void dlg_error(const char *msg)
{
    msg_dialog(XmDIALOG_ERROR, "xMDS ERROR", msg);
}

static int q_answer;
static void q_cb(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cb;
    q_answer = (int)(long)cd;
}

int dlg_question(const char *msg)
{
    Widget d;
    XmString s = XmStringCreateLtoR((char *)msg, XmFONTLIST_DEFAULT_TAG);
    Arg a[2];
    XtSetArg(a[0], XmNmessageString, s);
    XtSetArg(a[1], XmNdialogStyle, XmDIALOG_FULL_APPLICATION_MODAL);
    d = XmCreateQuestionDialog(toplevel, "questionDlg", a, 2);
    XmStringFree(s);
    XtVaSetValues(XtParent(d), XmNtitle, "xMDS", NULL);
    XtUnmanageChild(XmMessageBoxGetChild(d, XmDIALOG_HELP_BUTTON));
    XtAddCallback(d, XmNokCallback, q_cb, (XtPointer)1);
    XtAddCallback(d, XmNcancelCallback, q_cb, (XtPointer)0);
    q_answer = -1;
    XtManageChild(d);
    while (q_answer < 0) XtAppProcessEvent(app, XtIMAll);
    XtDestroyWidget(XtParent(d));
    return q_answer;
}

typedef struct {
    void (*cb)(const char *, void *);
    void *data;
} PromptCtx;

static void prompt_ok(Widget w, XtPointer cd, XtPointer cb)
{
    PromptCtx *pc = cd;
    XmSelectionBoxCallbackStruct *s = cb;
    char *txt = NULL;
    XmStringGetLtoR(s->value, XmFONTLIST_DEFAULT_TAG, &txt);
    if (txt) { pc->cb(txt, pc->data); XtFree(txt); }
    XtDestroyWidget(XtParent(w));
    free(pc);
}

static void prompt_cancel(Widget w, XtPointer cd, XtPointer cb)
{
    (void)cb;
    XtDestroyWidget(XtParent(w));
    free(cd);
}

void dlg_prompt(const char *title, const char *label, const char *init,
                void (*cb)(const char *, void *), void *data)
{
    PromptCtx *pc = calloc(1, sizeof *pc);
    XmString l = XmStringCreateLocalized((char *)label);
    XmString v = XmStringCreateLocalized((char *)init);
    Widget d;
    Arg a[2];
    pc->cb = cb;
    pc->data = data;
    XtSetArg(a[0], XmNselectionLabelString, l);
    XtSetArg(a[1], XmNtextString, v);
    d = XmCreatePromptDialog(toplevel, "promptDlg", a, 2);
    XmStringFree(l);
    XmStringFree(v);
    XtVaSetValues(XtParent(d), XmNtitle, title, NULL);
    XtUnmanageChild(XmSelectionBoxGetChild(d, XmDIALOG_HELP_BUTTON));
    XtAddCallback(d, XmNokCallback, prompt_ok, pc);
    XtAddCallback(d, XmNcancelCallback, prompt_cancel, pc);
    XtManageChild(d);
}

/* ------------------------------------------------------------------ */
/* file selection                                                     */
/* ------------------------------------------------------------------ */
typedef struct {
    void (*cb)(const char *, void *);
    void *data;
    int save;
} FileCtx;

static void file_ok(Widget w, XtPointer cd, XtPointer cb)
{
    FileCtx *fc = cd;
    XmFileSelectionBoxCallbackStruct *s = cb;
    char *fn = NULL;
    struct stat st;
    XmStringGetLtoR(s->value, XmFONTLIST_DEFAULT_TAG, &fn);
    if (!fn || !*fn || (fn[strlen(fn) - 1] == '/')) {
        if (fn) XtFree(fn);
        return;
    }
    if (fc->save && stat(fn, &st) == 0) {
        char msg[1200];
        snprintf(msg, sizeof msg, "%s exists.\nOverwrite?", fn);
        if (!dlg_question(msg)) { XtFree(fn); return; }
    }
    XtUnmanageChild(w);
    fc->cb(fn, fc->data);
    XtFree(fn);
    XtDestroyWidget(XtParent(w));
    free(fc);
}

static void file_cancel(Widget w, XtPointer cd, XtPointer cb)
{
    (void)cb;
    XtDestroyWidget(XtParent(w));
    free(cd);
}

static const char *file_initial;      /* proposed name (save dialogs) */

/* the name proposed by the next save dialog (the string must live until
   dlg_file is called) */
void dlg_file_initial(const char *path)
{
    file_initial = path;
}

void dlg_file(const char *title, const char *pattern, int save,
              void (*cb)(const char *, void *), void *data)
{
    FileCtx *fc = calloc(1, sizeof *fc);
    XmString pat = XmStringCreateLocalized((char *)pattern);
    Widget d;
    Arg a[2];
    fc->cb = cb;
    fc->data = data;
    fc->save = save;
    XtSetArg(a[0], XmNpattern, pat);
    d = XmCreateFileSelectionDialog(toplevel, "fileDlg", a, 1);
    XmStringFree(pat);
    XtVaSetValues(XtParent(d), XmNtitle, title, NULL);
    XtUnmanageChild(XmFileSelectionBoxGetChild(d, XmDIALOG_HELP_BUTTON));
    XtAddCallback(d, XmNokCallback, file_ok, fc);
    XtAddCallback(d, XmNcancelCallback, file_cancel, fc);
    if (save && D->filename[0] && !strcmp(pattern, "*.dsn")) {
        Widget t = XmFileSelectionBoxGetChild(d, XmDIALOG_TEXT);
        char cwd[1024], full[2100];
        if (D->filename[0] == '/') strlcpy0(full, D->filename, sizeof full);
        else if (getcwd(cwd, sizeof cwd))
            snprintf(full, sizeof full, "%s/%s", cwd, D->filename);
        else strlcpy0(full, D->filename, sizeof full);
        XmTextSetString(t, full);
    }
    if (save && file_initial && *file_initial) {
        const char *sl = strrchr(file_initial, '/');
        if (sl && sl != file_initial) {
            char dir[1100];
            XmString xd;
            snprintf(dir, sizeof dir, "%.*s", (int)(sl - file_initial),
                     file_initial);
            xd = XmStringCreateLocalized(dir);
            XtVaSetValues(d, XmNdirectory, xd, NULL);
            XmStringFree(xd);
        }
    }
    if (save && file_initial && *file_initial)
        XmTextSetString(XmFileSelectionBoxGetChild(d, XmDIALOG_TEXT),
                        (char *)file_initial);
    file_initial = NULL;
    XtManageChild(d);
}

/* ------------------------------------------------------------------ */
/* component parameter editor                                         */
/* ------------------------------------------------------------------ */
typedef struct {
    Widget dlg;
    Comp *comp;
    Widget name;
    Widget field[MAXPARAMS];
    int np;
    /* the model source of the part, as radio buttons (CompDef.model_types);
       typeidx = -1 when the part has no choice */
    int    typeidx;
    int    ntypes;
    char   typekey[4][16];
    Widget typebtn[4];
    char   typesel[16];
} EditCtx;

/* "key=Label|key=Label" -> the keys and the labels */
static int split_choices(const char *s, char key[][16], char lab[][48], int max)
{
    int n = 0;

    while (s && *s && n < max) {
        const char *bar = strchr(s, '|');
        const char *eq = memchr(s, '=', bar ? (size_t)(bar - s) : strlen(s));
        const char *ks = s, *ls = eq ? eq + 1 : s;
        size_t kl = eq ? (size_t)(eq - s) : (bar ? (size_t)(bar - s)
                                                : strlen(s));
        size_t ll = bar ? (size_t)(bar - ls) : strlen(ls);

        while (kl && isspace((unsigned char)*ks)) { ks++; kl--; }
        while (kl && isspace((unsigned char)ks[kl - 1])) kl--;
        while (ll && isspace((unsigned char)*ls)) { ls++; ll--; }
        while (ll && isspace((unsigned char)ls[ll - 1])) ll--;
        if (kl && kl < sizeof key[0]) {
            memcpy(key[n], ks, kl);
            key[n][kl] = 0;
            if (!ll || ll >= sizeof lab[0])
                snprintf(lab[n], sizeof lab[0], "%s", key[n]);
            else {
                memcpy(lab[n], ls, ll);
                lab[n][ll] = 0;
            }
            n++;
        }
        if (!bar) break;
        s = bar + 1;
    }
    return n;
}

/* the rows that do not apply to the model in use are hidden, their
   values are kept */
static void edit_visibility(EditCtx *e)
{
    int i;
    for (i = 0; i < e->np; i++) {
        if (!e->field[i]) continue;
        if (param_visible(e->comp->def, i, e->typesel))
            XtManageChild(XtParent(e->field[i]));
        else
            XtUnmanageChild(XtParent(e->field[i]));
    }
}

static void type_cb(Widget w, XtPointer cd, XtPointer cb)
{
    EditCtx *e;
    int i, sel = (int)(long)cd;
    (void)cb;
    XtVaGetValues(w, XmNuserData, &e, NULL);
    if (!e || !XmToggleButtonGetState(w)) return;
    for (i = 0; i < e->ntypes; i++)          /* one button only */
        if (e->typebtn[i] != w)
            XmToggleButtonSetState(e->typebtn[i], False, False);
    strlcpy0(e->typesel, e->typekey[sel], sizeof e->typesel);
    edit_visibility(e);
}

/* a row with the model source as radio buttons */
static Widget choice_row(Widget rc, const char *lab, const char *help,
                         const char *choices, const char *cur, int lw,
                         EditCtx *e)
{
    Widget f = XtVaCreateManagedWidget("row", xmFormWidgetClass, rc, NULL);
    Widget l = mklabel(f, "fieldLabel", lab), box, h = NULL;
    char key[4][16], txt[4][48];
    int n, i;
    Arg a[4];

    XtVaSetValues(l, XmNwidth, lw, XmNrecomputeSize, False,
                  XmNleftAttachment, XmATTACH_FORM,
                  XmNtopAttachment, XmATTACH_FORM,
                  XmNbottomAttachment, XmATTACH_FORM, NULL);
    n = split_choices(choices, key, txt, 4);
    XtSetArg(a[0], XmNorientation, XmHORIZONTAL);
    XtSetArg(a[1], XmNpacking, XmPACK_TIGHT);
    XtSetArg(a[2], XmNspacing, 10);
    box = XmCreateRadioBox(f, "typeBox", a, 3);
    XtVaSetValues(box, XmNleftAttachment, XmATTACH_WIDGET, XmNleftWidget, l,
                  XmNleftOffset, 4, XmNtopAttachment, XmATTACH_FORM,
                  XmNbottomAttachment, XmATTACH_FORM, NULL);
    for (i = 0; i < n; i++) {
        XmString s = XmStringCreateLocalized(txt[i]);
        Widget t = XtVaCreateManagedWidget("typeBtn",
                                           xmToggleButtonWidgetClass, box,
                                           XmNlabelString, s,
                                           XmNuserData, e, NULL);
        XmStringFree(s);
        XtAddCallback(t, XmNvalueChangedCallback, type_cb,
                      (XtPointer)(long)i);
        strlcpy0(e->typekey[i], key[i], sizeof e->typekey[i]);
        e->typebtn[i] = t;
    }
    XtManageChild(box);
    e->ntypes = n;
    for (i = 0; i < n && strcmp(e->typekey[i], cur ? cur : ""); i++)
        ;
    if (i >= n) i = 0;                  /* unknown value: the first */
    if (n > 0) {
        XmToggleButtonSetState(e->typebtn[i], True, False);
        strlcpy0(e->typesel, e->typekey[i], sizeof e->typesel);
    }
    if (help && *help) {
        h = mklabel(f, "fieldHelp", help);
        XtVaSetValues(h, XmNleftAttachment, XmATTACH_WIDGET,
                      XmNleftWidget, box, XmNleftOffset, 6,
                      XmNtopAttachment, XmATTACH_FORM,
                      XmNbottomAttachment, XmATTACH_FORM, NULL);
    }
    return f;
}

static int comp_alive(Comp *c)
{
    Comp *o;
    for (o = D->comps; o; o = o->next)
        if (o == c) return 1;
    return 0;
}

static int edit_apply(EditCtx *e)
{
    char *nm = XmTextFieldGetString(e->name), *p;
    Comp *o;
    int i;
    if (!comp_alive(e->comp)) { XtFree(nm); dlg_error("component was deleted"); return 1; }
    for (p = nm; *p; p++)
        if (!isalnum((unsigned char)*p) && *p != '_') {
            dlg_error("instance name: use letters, digits and _ only");
            XtFree(nm);
            return 0;
        }
    if (!*nm) { XtFree(nm); dlg_error("empty instance name"); return 0; }
    o = comp_find(nm);
    if (o && o != e->comp) {
        dlg_error("instance name already used");
        XtFree(nm);
        return 0;
    }
    undo_push();
    strlcpy0(e->comp->name, nm, NAMELEN);
    XtFree(nm);
    for (i = 0; i < e->np; i++) {
        char *v;
        if (!e->field[i]) continue;         /* the radio button row */
        v = XmTextFieldGetString(e->field[i]);
        strlcpy0(e->comp->val[i], v, VALLEN);
        XtFree(v);
    }
    if (e->typeidx >= 0)                    /* the model in use */
        strlcpy0(e->comp->val[e->typeidx], e->typesel, VALLEN);
    hier_resolve(e->comp);          /* SUB: pins of the new sub-design */
    design_modified();
    schem_redraw();
    if (e->comp->def->kind == CK_OPTIM || e->comp->def->kind == CK_VAR)
        plots_redraw_all();         /* goal barriers in the displays */
    return 1;
}

/* "Browse..." next to a File parameter (S1P / S2P) */
static EditCtx *browse_ctx;
static int browse_idx;

/* after choosing a model file: fill Model, or let the user pick one */
static void model_ok(Widget w, XtPointer cd, XtPointer cb)
{
    XmSelectionBoxCallbackStruct *sb = cb;
    char *txt = NULL, name[128] = "";
    int mi = (int)(long)cd;
    XmStringGetLtoR(sb->value, XmFONTLIST_DEFAULT_TAG, &txt);
    if (txt) {
        sscanf(txt, "%127s", name);
        if (browse_ctx && name[0])
            XmTextFieldSetString(browse_ctx->field[mi], name);
        XtFree(txt);
    }
    XtDestroyWidget(XtParent(w));
}

static void model_choose(const char *path)
{
    const CompDef *d = browse_ctx->comp->def;
    int mi = param_index(d, "Model"), n, i, k = 0;
    SpiceEntry *ent;
    XmString items[256], lab;
    char err[256], line[200], first[140] = "";
    Widget dl;
    Arg a[4];

    if (mi < 0) return;
    ent = calloc(256, sizeof *ent);
    n = spicelib_scan(path, ent, 256, err, sizeof err);
    if (n < 0) { dlg_error(err); free(ent); return; }
    for (i = 0; i < n; i++) {
        char nm[140];
        if (!spicelib_compatible(d, &ent[i])) continue;
        snprintf(nm, sizeof nm, ent[i].section[0] ? "%s@%s" : "%s",
                 ent[i].name, ent[i].section);
        if (!strcmp(ent[i].type, "subckt"))
            snprintf(line, sizeof line, "%-24s subcircuit, %d nodes", nm,
                     ent[i].nnodes);
        else
            snprintf(line, sizeof line, "%-24s %s model", nm, ent[i].type);
        if (k == 0) strlcpy0(first, nm, sizeof first);
        items[k++] = XmStringCreateLocalized(line);
    }
    free(ent);
    if (k == 0) {
        snprintf(err, sizeof err, "This file has no model or subcircuit "
                 "that fits a %s.", d->name);
        dlg_error(err);
        return;
    }
    if (k == 1) {               /* only one fits: take it */
        XmTextFieldSetString(browse_ctx->field[mi], first);
        XmStringFree(items[0]);
        return;
    }
    lab = XmStringCreateLocalized("Models and subcircuits that fit:");
    XtSetArg(a[0], XmNlistItems, items);
    XtSetArg(a[1], XmNlistItemCount, k);
    XtSetArg(a[2], XmNlistVisibleItemCount, k < 10 ? k : 10);
    XtSetArg(a[3], XmNselectionLabelString, lab);
    dl = XmCreateSelectionDialog(toplevel, "modelDlg", a, 4);
    for (i = 0; i < k; i++) XmStringFree(items[i]);
    XmStringFree(lab);
    XtVaSetValues(XtParent(dl), XmNtitle, "SELECT MODEL", NULL);
    XtUnmanageChild(XmSelectionBoxGetChild(dl, XmDIALOG_HELP_BUTTON));
    XtUnmanageChild(XmSelectionBoxGetChild(dl, XmDIALOG_APPLY_BUTTON));
    XtAddCallback(dl, XmNokCallback, model_ok, (XtPointer)(long)mi);
    XtAddCallback(dl, XmNcancelCallback, destroy_shell_cb, dl);
    XtManageChild(dl);
}

static void browse_done(const char *fn, void *data)
{
    char full[PATH_MAX], dir[PATH_MAX], *sl;
    const char *v = fn;
    size_t dl;
    (void)data;
    if (!browse_ctx) return;            /* parameter dialog was closed */
    if (realpath(fn, full)) {
        v = full;
        dir[0] = 0;
        if (D->filename[0] && realpath(D->filename, dir)) {
            if ((sl = strrchr(dir, '/'))) *sl = 0;
        } else if (!getcwd(dir, sizeof dir))
            dir[0] = 0;
        dl = strlen(dir);
        if (dl && !strncmp(full, dir, dl) && full[dl] == '/') v = full + dl + 1;
    }
    if (strlen(v) >= VALLEN) dlg_error("file path too long: move the file "
                                       "next to the design");
    XmTextFieldSetString(browse_ctx->field[browse_idx], (char *)v);
    /* a Touchstone file has no model to choose inside it */
    if (browse_ctx->comp->def->modtype &&
        strcmp(comp_model_type(browse_ctx->comp), "s2p"))
        model_choose(fn);
}

static void browse_cb(Widget w, XtPointer cd, XtPointer cb)
{
    EditCtx *e;
    const char *type;
    int snp;
    (void)cb;
    XtVaGetValues(w, XmNuserData, &e, NULL);
    browse_ctx = e;
    browse_idx = (int)(long)cd;
    type = comp_model_type(e->comp);
    snp = !strcmp(type, "s2p");
    dlg_file(snp ? "SELECT TOUCHSTONE FILE" :
             e->comp->def->modtype ? "SELECT SPICE MODEL FILE" :
             hier_is_sub(e->comp) ? "SELECT SUB-DESIGN" :
             "SELECT TOUCHSTONE FILE",
             snp ? (e->comp->def->npins <= 1 ? "*.[sS]1[pP]" : "*.[sS]2[pP]") :
             !strcmp(e->comp->def->name, "S1P") ? "*.[sS]1[pP]" :
             !strcmp(e->comp->def->name, "S2P") ? "*.[sS]2[pP]" :
             hier_is_sub(e->comp) ? "*.dsn" : "*",
             0, browse_done, NULL);
}

static void edit_cb(Widget w, XtPointer cd, XtPointer cb)
{
    EditCtx *e;
    const char *a = cd;
    (void)cb;
    XtVaGetValues(w, XmNuserData, &e, NULL);
    if (!strcmp(a, "ok")) { if (!edit_apply(e)) return; }
    else if (!strcmp(a, "apply")) { edit_apply(e); return; }
    if (browse_ctx == e) browse_ctx = NULL;
    XtDestroyWidget(XtParent(e->dlg));
    free(e);
}

void dlg_edit_comp(Comp *c)
{
    EditCtx *e = calloc(1, sizeof *e);
    char title[128];
    Widget rc, br, b, hdr;
    int i;

    if (c->def->kind == CK_GROUND) {
        status("ground has no parameters");
        free(e);
        return;
    }
    snprintf(title, sizeof title, "EDIT %s", c->name);
    e->comp = c;
    e->typeidx = param_choice(c->def);
    strlcpy0(e->typesel, comp_model_type(c), sizeof e->typesel);
    e->dlg = form_dialog(title);
    hdr = mklabel(e->dlg, "hdr", c->def->descr);
    XtVaSetValues(hdr, XmNtopAttachment, XmATTACH_FORM,
                  XmNleftAttachment, XmATTACH_FORM,
                  XmNrightAttachment, XmATTACH_FORM, NULL);
    rc = XtVaCreateManagedWidget("rows", xmRowColumnWidgetClass, e->dlg,
                                 XmNorientation, XmVERTICAL, XmNspacing, 2,
                                 XmNtopAttachment, XmATTACH_WIDGET,
                                 XmNtopWidget, hdr, XmNtopOffset, 6,
                                 XmNleftAttachment, XmATTACH_FORM,
                                 XmNrightAttachment, XmATTACH_FORM, NULL);
    if (e->typeidx >= 0) {              /* the model, as radio buttons */
        choice_row(rc, "Model", c->def->params[e->typeidx].help,
                   c->def->model_types, e->typesel, 80, e);
    }
    e->name = field_row(rc, "Name", c->name, "Instance name", 80, 200);
    e->np = c->def->nparams;
    for (i = 0; i < e->np; i++)
        if (i != e->typeidx)            /* the radio buttons replace it */
            e->field[i] = field_row(rc, c->def->params[i].name, c->val[i],
                                    c->def->params[i].help, 80, 200);
    for (i = 0; i < e->np; i++)
        if (e->field[i] && !strcmp(c->def->params[i].name, "File")) {
            Widget row = XtParent(e->field[i]);
            Widget bb = XtVaCreateManagedWidget("Browse...",
                            xmPushButtonWidgetClass, row,
                            XmNuserData, e,
                            XmNleftAttachment, XmATTACH_WIDGET,
                            XmNleftWidget, e->field[i], XmNleftOffset, 4,
                            NULL);
            WidgetList kids;
            Cardinal nk, k;
            XtAddCallback(bb, XmNactivateCallback, browse_cb, (XtPointer)(long)i);
            /* move the help label to the right of the button */
            XtVaGetValues(row, XmNchildren, &kids, XmNnumChildren, &nk, NULL);
            for (k = 0; k < nk; k++)
                if (!strcmp(XtName(kids[k]), "fieldHelp"))
                    XtVaSetValues(kids[k], XmNleftWidget, bb, NULL);
        }
    br = button_row(e->dlg, rc);
    b = mkbutton(br, "OK", edit_cb, "ok");
    XtVaSetValues(b, XmNuserData, e, NULL);
    XtVaSetValues(e->dlg, XmNdefaultButton, b, NULL);
    b = mkbutton(br, "Apply", edit_cb, "apply");
    XtVaSetValues(b, XmNuserData, e, NULL);
    b = mkbutton(br, "Cancel", edit_cb, "cancel");
    XtVaSetValues(b, XmNuserData, e, NULL);
    XtVaSetValues(e->dlg, XmNcancelButton, b, NULL);
    edit_visibility(e);                 /* hide what the model skips */
    XtManageChild(e->dlg);
    for (i = 0; i < e->np; i++)
        if (e->field[i] && XtIsManaged(e->field[i])) break;
    if (i < e->np) XmProcessTraversal(e->field[i], XmTRAVERSE_CURRENT);
    else XmProcessTraversal(e->name, XmTRAVERSE_CURRENT);
}

/* ------------------------------------------------------------------ */
/* trace dialog                                                       */
/* ------------------------------------------------------------------ */
typedef struct {
    Widget dlg, list, expr, ds, vecs;
    Plot *plot;
    int n;
    char tr[MAXTRACE][EXPRLEN];
} TraceCtx;

static int plot_alive(Plot *p)
{
    Plot *o;
    for (o = D->plots; o; o = o->next)
        if (o == p) return 1;
    return 0;
}

static void trace_fill(TraceCtx *t)
{
    int i;
    XmListDeleteAllItems(t->list);
    for (i = 0; i < t->n; i++) {
        XmString s = XmStringCreateLocalized(t->tr[i]);
        XmListAddItemUnselected(t->list, s, 0);
        XmStringFree(s);
    }
}

static int trace_selected(TraceCtx *t)
{
    int *pos = NULL, n = 0, r = -1;
    if (XmListGetSelectedPos(t->list, &pos, &n) && n > 0) r = pos[0] - 1;
    if (pos) XtFree((char *)pos);
    return r;
}

static void trace_apply(TraceCtx *t)
{
    char *ds;
    int i;
    if (!plot_alive(t->plot)) return;
    ds = XmTextFieldGetString(t->ds);
    strlcpy0(t->plot->dataset, ds, NAMELEN);
    XtFree(ds);
    t->plot->ntrace = t->n;
    for (i = 0; i < t->n; i++) strcpy(t->plot->trace[i], t->tr[i]);
    t->plot->nmark = 0;
    t->plot->msel = -1;
    t->plot->mdrag = 0;
    D->modified = 1;
    update_title();
    plot_redraw(t->plot);
}

static void trace_cb(Widget w, XtPointer cd, XtPointer cb)
{
    TraceCtx *t;
    const char *a = cd;
    char *e;
    int sel;
    (void)cb;
    XtVaGetValues(w, XmNuserData, &t, NULL);
    sel = trace_selected(t);
    if (!strcmp(a, "add") || !strcmp(a, "replace")) {
        e = XmTextFieldGetString(t->expr);
        if (*e) {
            if (!strcmp(a, "replace") && sel >= 0)
                strlcpy0(t->tr[sel], e, EXPRLEN);
            else if (t->n < MAXTRACE)
                strlcpy0(t->tr[t->n++], e, EXPRLEN);
            else
                dlg_error("maximum number of traces reached");
            if (strcmp(a, "replace")) XmTextFieldSetString(t->expr, "");
        }
        XtFree(e);
        trace_fill(t);
        trace_apply(t);
    } else if (!strcmp(a, "delete")) {
        if (sel >= 0) {
            memmove(t->tr[sel], t->tr[sel + 1], (t->n - sel - 1) * EXPRLEN);
            t->n--;
            trace_fill(t);
            trace_apply(t);
        }
    } else if (!strcmp(a, "ok")) {
        trace_apply(t);
        XtDestroyWidget(XtParent(t->dlg));
        free(t);
    } else if (!strcmp(a, "cancel")) {
        XtDestroyWidget(XtParent(t->dlg));
        free(t);
    }
}

static void trace_select_cb(Widget w, XtPointer cd, XtPointer cb)
{
    TraceCtx *t = cd;
    XmListCallbackStruct *l = cb;
    (void)w;
    if (l->item_position >= 1 && l->item_position <= t->n)
        XmTextFieldSetString(t->expr, t->tr[l->item_position - 1]);
}

static void vec_select_cb(Widget w, XtPointer cd, XtPointer cb)
{
    TraceCtx *t = cd;
    XmListCallbackStruct *l = cb;
    char *txt = NULL, *v;
    (void)w;
    XmStringGetLtoR(l->item, XmFONTLIST_DEFAULT_TAG, &txt);
    if (!txt) return;
    v = strstr(txt, ": ");
    v = v ? v + 2 : txt;
    if (l->reason == XmCR_DEFAULT_ACTION) {
        XmTextPosition pos = XmTextFieldGetInsertionPosition(t->expr);
        XmTextFieldInsert(t->expr, pos, v);
    } else
        XmTextFieldSetString(t->expr, v);
    XtFree(txt);
}

void dlg_traces(Plot *p)
{
    TraceCtx *t = calloc(1, sizeof *t);
    Widget l1, l2, l3, hint, br, b, rowf, dsl;
    Dataset *d;
    char title[128], dsnames[256] = "";
    Arg a[4];
    int i;

    t->plot = p;
    t->n = p->ntrace;
    for (i = 0; i < p->ntrace; i++) strcpy(t->tr[i], p->trace[i]);
    snprintf(title, sizeof title, "TRACES - %s", p->name);
    t->dlg = form_dialog(title);

    l1 = mklabel(t->dlg, "lab", "Traces:");
    XtVaSetValues(l1, XmNtopAttachment, XmATTACH_FORM,
                  XmNleftAttachment, XmATTACH_FORM, NULL);
    XtSetArg(a[0], XmNvisibleItemCount, 8);
    XtSetArg(a[1], XmNwidth, 300);
    XtSetArg(a[2], XmNselectionPolicy, XmBROWSE_SELECT);
    t->list = XmCreateScrolledList(t->dlg, "traceList", a, 3);
    XtVaSetValues(XtParent(t->list), XmNtopAttachment, XmATTACH_WIDGET,
                  XmNtopWidget, l1, XmNleftAttachment, XmATTACH_FORM, NULL);
    XtManageChild(t->list);
    XtAddCallback(t->list, XmNbrowseSelectionCallback, trace_select_cb, t);

    l2 = mklabel(t->dlg, "lab", "Available vectors (double click inserts):");
    XtVaSetValues(l2, XmNtopAttachment, XmATTACH_FORM,
                  XmNleftAttachment, XmATTACH_WIDGET,
                  XmNleftWidget, XtParent(t->list), XmNleftOffset, 10, NULL);
    XtSetArg(a[0], XmNvisibleItemCount, 8);
    XtSetArg(a[1], XmNwidth, 300);
    XtSetArg(a[2], XmNselectionPolicy, XmBROWSE_SELECT);
    t->vecs = XmCreateScrolledList(t->dlg, "vecList", a, 3);
    XtVaSetValues(XtParent(t->vecs), XmNtopAttachment, XmATTACH_WIDGET,
                  XmNtopWidget, l2, XmNleftAttachment, XmATTACH_WIDGET,
                  XmNleftWidget, XtParent(t->list), XmNleftOffset, 10,
                  XmNrightAttachment, XmATTACH_FORM, NULL);
    XtManageChild(t->vecs);
    XtAddCallback(t->vecs, XmNbrowseSelectionCallback, vec_select_cb, t);
    XtAddCallback(t->vecs, XmNdefaultActionCallback, vec_select_cb, t);
    for (d = datasets; d; d = d->next) {
        int k;
        if (strlen(dsnames) < 200) {
            strcat(dsnames, " ");
            strcat(dsnames, d->name);
        }
        for (k = 0; k < d->nvars; k++) {
            char buf[300];
            XmString s;
            snprintf(buf, sizeof buf, "%s: %s", d->name, d->vname[k]);
            s = XmStringCreateLocalized(buf);
            XmListAddItemUnselected(t->vecs, s, 0);
            XmStringFree(s);
        }
    }

    rowf = XtVaCreateManagedWidget("rowf", xmRowColumnWidgetClass, t->dlg,
                                   XmNorientation, XmVERTICAL,
                                   XmNtopAttachment, XmATTACH_WIDGET,
                                   XmNtopWidget, XtParent(t->list),
                                   XmNtopOffset, 8,
                                   XmNleftAttachment, XmATTACH_FORM,
                                   XmNrightAttachment, XmATTACH_FORM, NULL);
    t->expr = field_row(rowf, "Expression", "", NULL, 100, 420);
    XtAddCallback(t->expr, XmNactivateCallback, trace_cb, "add");
    XtVaSetValues(t->expr, XmNuserData, t, NULL);
    {
        char h[300];
        snprintf(h, sizeof h, "blank = automatic;  available:%s",
                 dsnames[0] ? dsnames : " (simulate first)");
        t->ds = field_row(rowf, "Dataset", p->dataset, h, 100, 120);
    }
    dsl = rowf;
    hint = mklabel(t->dlg, "hint",
        "Examples:  db(S21)  S11  v(out)  db(v(out)/v(in))  phase(S21)\n"
        "  vswr(S11)  zin(S11)  gd(S21)  unwrap(S21)  i(v1)*1000  AC1:v(out)\n"
        "Functions: db db10 dbm mag phase unwrap real imag conj sqrt exp\n"
        "           ln log10 vswr zin yin gd deriv sin cos tan\n"
        "Stability: rollett()  gmax()  stabin(f)  stabout(f)  (ports 1-2)\n"
        "Noise (.s2p noise data): nf()  nfmin  gopt  nfcirc(NF,f)\n"
        "Gain circles (dB): gainin(G,f)  gainout(G,f)   e.g. gainout(14,2G)");
    XtVaSetValues(hint, XmNtopAttachment, XmATTACH_WIDGET, XmNtopWidget, dsl,
                  XmNtopOffset, 6, XmNleftAttachment, XmATTACH_FORM, NULL);
    (void)l3;

    br = button_row(t->dlg, hint);
    b = mkbutton(br, "Add", trace_cb, "add");        XtVaSetValues(b, XmNuserData, t, NULL);
    b = mkbutton(br, "Replace", trace_cb, "replace"); XtVaSetValues(b, XmNuserData, t, NULL);
    b = mkbutton(br, "Delete", trace_cb, "delete");  XtVaSetValues(b, XmNuserData, t, NULL);
    b = mkbutton(br, "OK", trace_cb, "ok");          XtVaSetValues(b, XmNuserData, t, NULL);
    b = mkbutton(br, "Cancel", trace_cb, "cancel");  XtVaSetValues(b, XmNuserData, t, NULL);
    trace_fill(t);
    XtManageChild(t->dlg);
    XmProcessTraversal(t->expr, XmTRAVERSE_CURRENT);
}

/* ------------------------------------------------------------------ */
/* axes dialog                                                        */
/* ------------------------------------------------------------------ */
typedef struct {
    Widget dlg, autot, logt, f[4];
    Plot *plot;
} AxesCtx;

static void axes_cb(Widget w, XtPointer cd, XtPointer cb)
{
    AxesCtx *a;
    (void)cb;
    XtVaGetValues(w, XmNuserData, &a, NULL);
    if (!strcmp(cd, "ok") && plot_alive(a->plot)) {
        double v[4];
        int i;
        for (i = 0; i < 4; i++) {
            char *s = XmTextFieldGetString(a->f[i]);
            if (!parse_value(s, &v[i])) v[i] = atof(s);
            XtFree(s);
        }
        a->plot->xmin = v[0]; a->plot->xmax = v[1];
        a->plot->ymin = v[2]; a->plot->ymax = v[3];
        a->plot->autoscale = XmToggleButtonGetState(a->autot);
        a->plot->xlog = XmToggleButtonGetState(a->logt);
        D->modified = 1;
        plot_redraw(a->plot);
    }
    XtDestroyWidget(XtParent(a->dlg));
    free(a);
}

void dlg_axes(Plot *p)
{
    AxesCtx *a = calloc(1, sizeof *a);
    Widget rc, br, b;
    char buf[4][64];
    double v[4];
    int i;
    static const char *lab[4] = { "X min", "X max", "Y min", "Y max" };

    a->plot = p;
    a->dlg = form_dialog("AXES");
    rc = XtVaCreateManagedWidget("rows", xmRowColumnWidgetClass, a->dlg,
                                 XmNorientation, XmVERTICAL,
                                 XmNtopAttachment, XmATTACH_FORM,
                                 XmNleftAttachment, XmATTACH_FORM,
                                 XmNrightAttachment, XmATTACH_FORM, NULL);
    a->autot = XtVaCreateManagedWidget("Autoscale", xmToggleButtonWidgetClass,
                                       rc, XmNset, p->autoscale ? XmSET : XmUNSET,
                                       NULL);
    a->logt = XtVaCreateManagedWidget("Logarithmic X axis",
                                      xmToggleButtonWidgetClass, rc,
                                      XmNset, p->xlog ? XmSET : XmUNSET, NULL);
    v[0] = p->autoscale ? p->cx0 : p->xmin;
    v[1] = p->autoscale ? p->cx1 : p->xmax;
    v[2] = p->autoscale ? p->cy0 : p->ymin;
    v[3] = p->autoscale ? p->cy1 : p->ymax;
    for (i = 0; i < 4; i++) {
        snprintf(buf[i], sizeof buf[i], "%.6g", v[i]);
        a->f[i] = field_row(rc, lab[i], buf[i],
                            i == 3 ? "(polar: radius)" : NULL, 70, 140);
    }
    br = button_row(a->dlg, rc);
    b = mkbutton(br, "OK", axes_cb, "ok");
    XtVaSetValues(b, XmNuserData, a, NULL);
    b = mkbutton(br, "Cancel", axes_cb, "cancel");
    XtVaSetValues(b, XmNuserData, a, NULL);
    XtManageChild(a->dlg);
}

/* ------------------------------------------------------------------ */
/* microstrip calculator (Workbench)                                  */
/* ------------------------------------------------------------------ */
typedef struct {
    Widget dlg, h, er, f, w, l, z0, e, eeff;
} LcCtx;

static double fget(Widget t, double def)
{
    char *s = XmTextFieldGetString(t);
    double v;
    if (!parse_value(s, &v)) v = def;
    XtFree(s);
    return v;
}

static void fset(Widget t, const char *fmt, double v)
{
    char buf[64];
    snprintf(buf, sizeof buf, fmt, v);
    XmTextFieldSetString(t, buf);
}

static void lc_cb(Widget w, XtPointer cd, XtPointer cb)
{
    LcCtx *c;
    const char *a = cd;
    double h, er, f, z0, ee, wd, l, e, lambda;
    (void)cb;
    XtVaGetValues(w, XmNuserData, &c, NULL);
    if (!strcmp(a, "close")) {
        XtDestroyWidget(XtParent(c->dlg));
        free(c);
        return;
    }
    h = fget(c->h, 0.635e-3);
    er = fget(c->er, 9.8);
    f = fget(c->f, 1e9);
    if (h <= 0 || er < 1 || f <= 0) { dlg_error("invalid substrate/frequency"); return; }
    if (!strcmp(a, "analyze")) {
        wd = fget(c->w, 0.6e-3);
        l = fget(c->l, 10e-3);
        microstrip_analyze(wd, h, er, &z0, &ee);
        lambda = 299792458.0 / (f * sqrt(ee));
        fset(c->z0, "%.4f", z0);
        fset(c->e, "%.3f", l / lambda * 360.0);
        fset(c->eeff, "%.4f", ee);
    } else {
        z0 = fget(c->z0, 50);
        e = fget(c->e, 90);
        wd = microstrip_synth(z0, h, er);
        microstrip_analyze(wd, h, er, &z0, &ee);
        lambda = 299792458.0 / (f * sqrt(ee));
        fset(c->w, "%.5gmm", wd * 1e3);
        fset(c->l, "%.5gmm", e / 360.0 * lambda * 1e3);
        fset(c->eeff, "%.4f", ee);
    }
}

void dlg_linecalc(void)
{
    LcCtx *c = calloc(1, sizeof *c);
    Widget rc, br, b, hdr;
    char hs[64] = "0.635mm", ers[64] = "9.8";
    Comp *m;
    for (m = D->comps; m; m = m->next)
        if (m->def->kind == CK_MSUB) {
            strlcpy0(hs, comp_param(m, "H"), sizeof hs);
            strlcpy0(ers, comp_param(m, "Er"), sizeof ers);
            break;
        }
    c->dlg = form_dialog("WORKBENCH - MICROSTRIP CALCULATOR");
    hdr = mklabel(c->dlg, "hdr", "Microstrip line (Hammerstad-Jensen, zero thickness)");
    XtVaSetValues(hdr, XmNtopAttachment, XmATTACH_FORM,
                  XmNleftAttachment, XmATTACH_FORM, NULL);
    rc = XtVaCreateManagedWidget("rows", xmRowColumnWidgetClass, c->dlg,
                                 XmNorientation, XmVERTICAL,
                                 XmNtopAttachment, XmATTACH_WIDGET,
                                 XmNtopWidget, hdr, XmNtopOffset, 6,
                                 XmNleftAttachment, XmATTACH_FORM,
                                 XmNrightAttachment, XmATTACH_FORM, NULL);
    c->h = field_row(rc, "H", hs, "substrate thickness", 60, 120);
    c->er = field_row(rc, "Er", ers, "relative permittivity", 60, 120);
    c->f = field_row(rc, "Freq", "1GHz", "frequency", 60, 120);
    XtVaCreateManagedWidget("sep", xmSeparatorWidgetClass, rc, NULL);
    c->w = field_row(rc, "W", "0.6mm", "strip width", 60, 120);
    c->l = field_row(rc, "L", "10mm", "physical length", 60, 120);
    XtVaCreateManagedWidget("sep", xmSeparatorWidgetClass, rc, NULL);
    c->z0 = field_row(rc, "Z0", "50", "characteristic impedance (Ohm)", 60, 120);
    c->e = field_row(rc, "E", "90", "electrical length (deg)", 60, 120);
    c->eeff = field_row(rc, "Eeff", "", "effective permittivity", 60, 120);
    br = button_row(c->dlg, rc);
    b = mkbutton(br, "ANALYZE  W,L -> Z0,E", lc_cb, "analyze");
    XtVaSetValues(b, XmNuserData, c, NULL);
    b = mkbutton(br, "SYNTHESIZE  Z0,E -> W,L", lc_cb, "synth");
    XtVaSetValues(b, XmNuserData, c, NULL);
    b = mkbutton(br, "Close", lc_cb, "close");
    XtVaSetValues(b, XmNuserData, c, NULL);
    XtManageChild(c->dlg);
}

/* ------------------------------------------------------------------ */
/* part list                                                          */
/* ------------------------------------------------------------------ */
static void part_ok(Widget w, XtPointer cd, XtPointer cb)
{
    XmSelectionBoxCallbackStruct *s = cb;
    char *txt = NULL, name[NAMELEN];
    (void)cd;
    XmStringGetLtoR(s->value, XmFONTLIST_DEFAULT_TAG, &txt);
    if (txt) {
        const CompDef *d;
        sscanf(txt, "%31s", name);
        d = complib_find(name);
        if (d) schem_insert(d);
        else dlg_error("unknown component");
        XtFree(txt);
    }
    XtDestroyWidget(XtParent(w));
}

void dlg_part_list(void)
{
    XmString *items = calloc(ncomplib, sizeof(XmString));
    XmString lab = XmStringCreateLocalized("Component:");
    Widget d;
    Arg a[4];
    int i;
    for (i = 0; i < ncomplib; i++) {
        char buf[160];
        snprintf(buf, sizeof buf, "%-8s %-11s %s", complib[i].name,
                 complib[i].palette, complib[i].descr);
        items[i] = XmStringCreateLocalized(buf);
    }
    XtSetArg(a[0], XmNlistItems, items);
    XtSetArg(a[1], XmNlistItemCount, ncomplib);
    XtSetArg(a[2], XmNlistVisibleItemCount, 18);
    XtSetArg(a[3], XmNselectionLabelString, lab);
    d = XmCreateSelectionDialog(toplevel, "partDlg", a, 4);
    for (i = 0; i < ncomplib; i++) XmStringFree(items[i]);
    free(items);
    XmStringFree(lab);
    XtVaSetValues(XtParent(d), XmNtitle, "MORE PARTS", NULL);
    XtUnmanageChild(XmSelectionBoxGetChild(d, XmDIALOG_HELP_BUTTON));
    XtUnmanageChild(XmSelectionBoxGetChild(d, XmDIALOG_APPLY_BUTTON));
    XtAddCallback(d, XmNokCallback, part_ok, NULL);
    XtAddCallback(d, XmNcancelCallback, destroy_shell_cb, d);
    XtManageChild(d);
}

/* ------------------------------------------------------------------ */
/* text windows (simulation log, netlist)                             */
/* ------------------------------------------------------------------ */
typedef struct { char key[16]; MdiWin *win; Widget text; } TextWin;
static TextWin textwins[6];

static void textwin_close(MdiWin *m, void *d)
{
    TextWin *t = d;
    mdi_destroy(m);
    t->win = NULL;
    t->text = NULL;
}

void textwin_show(const char *which, const char *title, const char *text)
{
    char key[16];
    int refresh_only = 0, i;
    TextWin *t = NULL;
    size_t L;
    strlcpy0(key, which, sizeof key);
    L = strlen(key);
    if (L && key[L - 1] == '?') { key[L - 1] = 0; refresh_only = 1; }
    for (i = 0; i < 6; i++)
        if (!strcmp(textwins[i].key, key)) { t = &textwins[i]; break; }
    if (!t) {
        if (refresh_only) return;
        for (i = 0; i < 6; i++)
            if (!textwins[i].key[0]) { t = &textwins[i]; break; }
        if (!t) return;
        strlcpy0(t->key, key, sizeof t->key);
    }
    if (!t->win) {
        Arg a[8];
        int n = 0;
        if (refresh_only) return;
        t->win = mdi_create(title ? title : key, 200 + 30 * i, 120 + 30 * i,
                            620, 420, textwin_close, t);
        XtSetArg(a[n], XmNeditMode, XmMULTI_LINE_EDIT); n++;
        XtSetArg(a[n], XmNeditable, False); n++;
        XtSetArg(a[n], XmNcursorPositionVisible, False); n++;
        XtSetArg(a[n], XmNwordWrap, False); n++;
        t->text = XmCreateScrolledText(t->win->work, "textView", a, n);
        XtVaSetValues(XtParent(t->text), XmNtopAttachment, XmATTACH_FORM,
                      XmNleftAttachment, XmATTACH_FORM,
                      XmNrightAttachment, XmATTACH_FORM,
                      XmNbottomAttachment, XmATTACH_FORM, NULL);
        XtManageChild(t->text);
        mdi_show(t->win);
    } else if (!refresh_only) {
        if (t->win->icon) {
            XtDestroyWidget(t->win->icon);
            t->win->icon = NULL;
            XtManageChild(t->win->frame);
        }
        mdi_raise(t->win);
    }
    XmTextSetString(t->text, (char *)(text ? text : ""));
}

/* ------------------------------------------------------------------ */
/* help                                                               */
/* ------------------------------------------------------------------ */
void dlg_keys_help(void)
{
    dlg_message("KEYS AND MOUSE",
        "CIRCUIT PAGE\n"
        "  Left button      select / drag to move / box select\n"
        "  Shift+Left       add to selection\n"
        "  Double click     edit component parameters\n"
        "  Right button     cancel current command (on a part: edit)\n"
        "  Middle drag      pan            Wheel   zoom\n"
        "  w  wire mode (space flips the corner, double click ends)\n"
        "  r  rotate   m  mirror   e  edit   c  copy   v  move\n"
        "  x  deactivate / activate a component or controller (pins open)\n"
        "  X  deactivate and short a component (its pins one node)\n"
        "  g  ground   p  port     n  net name   t  text   i  part list\n"
        "  Del delete  f  fit   +/- zoom   arrows pan   Esc  cancel\n"
        "  Ctrl+Z/Y undo/redo   Ctrl+S save   Ctrl+O open\n"
        "  F5 simulate   F6 optimize   F7 Monte Carlo   F8 parameter sweep\n"
        "\n"
        "DISPLAY\n"
        "  Left click       place marker (max 4)    Right click remove\n"
        "  press a marker   select it (ring) and drag it to another point\n"
        "  MARKER menu      Min / Max / 3 dB bandwidth of the trace,\n"
        "                   SWR circle on a Smith chart, clear markers\n"
        "  Left drag        zoom box (RECT)         AUTO restores\n"
        "  Double click     trace setup             Wheel scrolls TABLE\n"
        "\n"
        "Values accept engineering suffixes: f p n u m k M(=mega) G T,\n"
        "meg, and units are ignored (1.5pF, 2.4GHz, 0.6mm, 20mil).");
}

void dlg_about(void)
{
    char msg[1024];
    snprintf(msg, sizeof msg,
             "xMDS %s\n\n"
             "A tribute to the HP 85150B Microwave Design System,\n"
             "re-implemented with X11 and Motif only.\n\n"
             "Simulation engine : %s (batch mode)\n"
             "Analyses          : DC OP, DC sweep, AC, transient,\n"
             "                    S-parameters (.sp)\n"
	     "\n"
	     "Th Scordilis 1994-2026\n\n"
             "Temporary dir     : %s%s\n"
             "Debug mode        : %s",
             XMDS_VERSION, sim_ngspice_path(), sim_tmpdir(),
             sim_debug() ? " (kept)" : "",
             sim_debug() ? "on: every intermediate file is kept"
                         : "off: the temporary files are removed");
    dlg_message("ABOUT xMDS", msg);
}

/* ------------------------------------------------------------------ */
/* Touchstone data files                                              */
/* ------------------------------------------------------------------ */
static void import_cb(const char *fn, void *d)
{
    char err[256];
    Dataset *ds;
    (void)d;
    ds = data_import_touchstone(fn, err, sizeof err);
    if (!ds) {
        char msg[1400];
        snprintf(msg, sizeof msg, "cannot import %s\n%s", fn, err);
        dlg_error(msg);
        return;
    }
    if (err[0]) dlg_error(err);
    D->modified = 1;
    update_title();
    {
        /* re-import: reuse the display already showing this dataset */
        Plot *p;
        for (p = D->plots; p; p = p->next)
            if (!strcasecmp(p->dataset, ds->name)) break;
        if (!p) plot_create_for_dataset(ds);
    }
    plots_redraw_all();
    status("imported %s as dataset %s (%d port%s, %d points)", fn, ds->name,
           ds->nports, ds->nports > 1 ? "s" : "", ds->npts);
}

void dlg_import_touchstone(void)
{
    dlg_file("IMPORT TOUCHSTONE FILE", "*.[sS]*[pP]", 0, import_cb, NULL);
}

static void rmdata_ok(Widget w, XtPointer cd, XtPointer cb)
{
    XmSelectionBoxCallbackStruct *s = cb;
    char *txt = NULL, name[NAMELEN] = "";
    (void)cd;
    XmStringGetLtoR(s->value, XmFONTLIST_DEFAULT_TAG, &txt);
    if (txt) {
        Dataset *ds;
        sscanf(txt, "%31s", name);
        ds = dataset_find(name);
        if (ds && ds->imported) {
            dataset_remove(ds);
            D->modified = 1;
            update_title();
            plots_redraw_all();
            status("data file %s removed", name);
        } else if (name[0])
            dlg_error("not an imported data file");
        XtFree(txt);
    }
    XtDestroyWidget(XtParent(w));
}

void dlg_remove_datafile(void)
{
    XmString items[64];
    XmString lab = XmStringCreateLocalized("Imported dataset:");
    Widget d;
    Arg a[4];
    Dataset *ds;
    int n = 0, i;
    for (ds = datasets; ds && n < 64; ds = ds->next) {
        char buf[1200];
        if (!ds->imported) continue;
        snprintf(buf, sizeof buf, "%-16s %s", ds->name, ds->source);
        items[n++] = XmStringCreateLocalized(buf);
    }
    if (!n) {
        XmStringFree(lab);
        dlg_message("REMOVE DATA FILE", "No data file is imported.");
        return;
    }
    XtSetArg(a[0], XmNlistItems, items);
    XtSetArg(a[1], XmNlistItemCount, n);
    XtSetArg(a[2], XmNlistVisibleItemCount, n < 8 ? n : 8);
    XtSetArg(a[3], XmNselectionLabelString, lab);
    d = XmCreateSelectionDialog(toplevel, "rmdataDlg", a, 4);
    for (i = 0; i < n; i++) XmStringFree(items[i]);
    XmStringFree(lab);
    XtVaSetValues(XtParent(d), XmNtitle, "REMOVE DATA FILE", NULL);
    XtUnmanageChild(XmSelectionBoxGetChild(d, XmDIALOG_HELP_BUTTON));
    XtUnmanageChild(XmSelectionBoxGetChild(d, XmDIALOG_APPLY_BUTTON));
    XtAddCallback(d, XmNokCallback, rmdata_ok, NULL);
    XtAddCallback(d, XmNcancelCallback, destroy_shell_cb, d);
    XtManageChild(d);
}

/* ------------------------------------------------------------------ */
/* Touchstone export                                                  */
/* ------------------------------------------------------------------ */
static int ts_fmt = TS_MA, ts_unit = 3;
static char ts_ds[NAMELEN];

static void ts_opt_cb(Widget w, XtPointer cd, XtPointer cb)
{
    long v = (long)cd;
    (void)w; (void)cb;
    if (v >= 10) ts_unit = (int)(v - 10);
    else ts_fmt = (int)v;
}

static void ts_file_cb(const char *fn, void *d)
{
    char err[300];
    Dataset *ds = dataset_find(ts_ds);
    int n;
    (void)d;
    if (!ds) { dlg_error("the dataset no longer exists"); return; }
    n = touchstone_write(ds, fn, ts_fmt, ts_unit, err, sizeof err);
    if (!n) { dlg_error(err); return; }
    {
        char ext[16];
        const char *dot = strrchr(fn, '.');
        snprintf(ext, sizeof ext, ".s%dp", n);
        if (!dot || strcasecmp(dot, ext))
            status("%s written (%d-port, %d points); the usual extension "
                   "is %s", fn, n, ds->npts, ext);
        else
            status("%s written (%d-port, %d points)", fn, n, ds->npts);
    }
}

static void ts_ok(Widget w, XtPointer cd, XtPointer cb)
{
    XmSelectionBoxCallbackStruct *s = cb;
    char *txt = NULL, pat[16], init[1200], stem[256] = "xmds";
    Dataset *ds;
    int n;
    (void)cd;
    XmStringGetLtoR(s->value, XmFONTLIST_DEFAULT_TAG, &txt);
    ts_ds[0] = 0;
    if (txt) { sscanf(txt, "%31s", ts_ds); XtFree(txt); }
    ds = dataset_find(ts_ds);
    n = touchstone_nports(ds);
    if (!n) { dlg_error("select a dataset with S-parameters"); return; }
    XtDestroyWidget(XtParent(w));
    /* proposed name: <design>_<dataset>.sNp next to the design */
    if (D->filename[0]) {
        const char *b = strrchr(D->filename, '/');
        char *dot;
        strlcpy0(stem, b ? b + 1 : D->filename, sizeof stem);
        dot = strrchr(stem, '.');
        if (dot) *dot = 0;
    }
    {
        char dir[1024] = ".";
        const char *sl = strrchr(D->filename, '/');
        if (sl) snprintf(dir, sizeof dir, "%.*s", (int)(sl - D->filename),
                         D->filename);
        else if (!getcwd(dir, sizeof dir)) strcpy(dir, ".");
        snprintf(init, sizeof init, "%s/%s_%s.s%dp", dir, stem, ds->name, n);
    }
    snprintf(pat, sizeof pat, "*.s%dp", n);
    file_initial = init;
    dlg_file("EXPORT TOUCHSTONE", pat, 1, ts_file_cb, NULL);
}

static Widget ts_option(Widget parent, const char *label, const char **items,
                        int n, int cur, long base)
{
    Widget pull = XmCreatePulldownMenu(parent, "tsPull", NULL, 0), opt, it;
    XmString lab = XmStringCreateLocalized((char *)label);
    Arg a[2];
    int i;
    for (i = 0; i < n; i++) {
        it = XtVaCreateManagedWidget(items[i], xmPushButtonWidgetClass, pull,
                                     NULL);
        XtAddCallback(it, XmNactivateCallback, ts_opt_cb,
                      (XtPointer)(base + i));
        if (i == cur) XtVaSetValues(pull, XmNmenuHistory, it, NULL);
    }
    XtSetArg(a[0], XmNsubMenuId, pull);
    XtSetArg(a[1], XmNlabelString, lab);
    opt = XmCreateOptionMenu(parent, "tsOpt", a, 2);
    XmStringFree(lab);
    XtManageChild(opt);
    return opt;
}

void dlg_export_touchstone(void)
{
    static const char *fmts[] = { "MA  magnitude / angle", "DB  dB / angle",
                                  "RI  real / imaginary" };
    static const char *units[] = { "Hz", "kHz", "MHz", "GHz" };
    XmString items[64];
    XmString lab = XmStringCreateLocalized("Dataset with S-parameters:");
    XmString llab = XmStringCreateLocalized("Datasets");
    Widget d, rc;
    Arg a[5];
    Dataset *ds;
    int n = 0, i, sel = -1;
    for (ds = datasets; ds && n < 64; ds = ds->next) {
        char buf[1300];
        int np = touchstone_nports(ds);
        if (!np) continue;
        {
            const char *src = strrchr(ds->source, '/');
            snprintf(buf, sizeof buf, "%-13s %d-port, %d points, %s", ds->name,
                     np, ds->npts, !ds->imported ? "simulated" :
                     src ? src + 1 : ds->source);
        }
        if (!strcmp(ds->name, ts_ds) || (sel < 0 && !ds->imported)) sel = n;
        items[n++] = XmStringCreateLocalized(buf);
    }
    if (!n) {
        XmStringFree(lab);
        dlg_message("EXPORT TOUCHSTONE", "There are no S-parameters to "
                    "export.\nSimulate a design with an SP analysis, or "
                    "import a Touchstone file.");
        return;
    }
    XtSetArg(a[0], XmNlistItems, items);
    XtSetArg(a[1], XmNlistItemCount, n);
    XtSetArg(a[2], XmNlistVisibleItemCount, n < 8 ? n : 8);
    XtSetArg(a[3], XmNselectionLabelString, lab);
    XtSetArg(a[4], XmNlistLabelString, llab);
    d = XmCreateSelectionDialog(toplevel, "tsDlg", a, 5);
    XmStringFree(lab);
    XmStringFree(llab);
    XtVaSetValues(XtParent(d), XmNtitle, "EXPORT TOUCHSTONE", NULL);
    XtUnmanageChild(XmSelectionBoxGetChild(d, XmDIALOG_HELP_BUTTON));
    XtUnmanageChild(XmSelectionBoxGetChild(d, XmDIALOG_APPLY_BUTTON));
    rc = XtVaCreateManagedWidget("tsWork", xmRowColumnWidgetClass, d,
                                 XmNorientation, XmVERTICAL, NULL);
    ts_option(rc, "Format:   ", fmts, 3, ts_fmt, 0);
    ts_option(rc, "Frequency:", units, 4, ts_unit, 10);
    XmListSelectPos(XmSelectionBoxGetChild(d, XmDIALOG_LIST),
                    (sel < 0 ? 0 : sel) + 1, True);
    for (i = 0; i < n; i++) XmStringFree(items[i]);
    XtAddCallback(d, XmNokCallback, ts_ok, NULL);
    XtAddCallback(d, XmNcancelCallback, destroy_shell_cb, d);
    XtManageChild(d);
}
