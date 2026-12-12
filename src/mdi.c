/*
 * xMDS - mdi.c : MDS style internal windows living on the desktop.
 *   Title bar drag = move, border drag = resize, buttons = iconify,
 *   maximize, close.
 */
#include <stdlib.h>
#include <string.h>
#include <X11/cursorfont.h>
#include <Xm/Form.h>
#include <Xm/Label.h>
#include <Xm/PushB.h>
#include <Xm/DrawingA.h>
#include "xmds.h"

#define BORDER 5

enum { DRAG_NONE, DRAG_MOVE, DRAG_RESIZE };

static Cursor cur_move, cur_size;

void mdi_raise(MdiWin *m)
{
    if (m && XtIsRealized(m->frame))
        XRaiseWindow(XtDisplay(m->frame), XtWindow(m->frame));
}

void mdi_geometry(MdiWin *m, int *x, int *y, int *w, int *h)
{
    Position px, py;
    Dimension pw, ph;
    if (m->maximized) {
        *x = m->sx; *y = m->sy; *w = m->sw; *h = m->sh;
        return;
    }
    XtVaGetValues(m->frame, XmNx, &px, XmNy, &py, XmNwidth, &pw,
                  XmNheight, &ph, NULL);
    *x = px; *y = py; *w = pw; *h = ph;
}

static void title_event(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    MdiWin *m = cd;
    (void)w; (void)cont;
    switch (ev->type) {
    case ButtonPress:
        mdi_raise(m);
        if (ev->xbutton.button != 1 || m->maximized) return;
        m->drag_mode = DRAG_MOVE;
        m->drag_rx = ev->xbutton.x_root;
        m->drag_ry = ev->xbutton.y_root;
        XtVaGetValues(m->frame, XmNx, &m->drag_x, XmNy, &m->drag_y, NULL);
        break;
    case MotionNotify:
        if (m->drag_mode == DRAG_MOVE) {
            int nx = m->drag_x + ev->xmotion.x_root - m->drag_rx;
            int ny = m->drag_y + ev->xmotion.y_root - m->drag_ry;
            if (ny < 0) ny = 0;
            XtVaSetValues(m->frame, XmNx, (Position)nx, XmNy, (Position)ny,
                          NULL);
        }
        break;
    case ButtonRelease:
        m->drag_mode = DRAG_NONE;
        break;
    }
}

static void border_event(Widget w, XtPointer cd, XEvent *ev, Boolean *cont)
{
    MdiWin *m = cd;
    (void)w; (void)cont;
    switch (ev->type) {
    case ButtonPress:
        mdi_raise(m);
        if (ev->xbutton.button != 1 || m->maximized) return;
        m->drag_mode = DRAG_RESIZE;
        m->drag_rx = ev->xbutton.x_root;
        m->drag_ry = ev->xbutton.y_root;
        XtVaGetValues(m->frame, XmNwidth, &m->drag_w, XmNheight, &m->drag_h,
                      NULL);
        break;
    case MotionNotify:
        if (m->drag_mode == DRAG_RESIZE) {
            int nw = m->drag_w + ev->xmotion.x_root - m->drag_rx;
            int nh = m->drag_h + ev->xmotion.y_root - m->drag_ry;
            if (nw < 160) nw = 160;
            if (nh < 120) nh = 120;
            XtVaSetValues(m->frame, XmNwidth, (Dimension)nw,
                          XmNheight, (Dimension)nh, NULL);
        }
        break;
    case ButtonRelease:
        m->drag_mode = DRAG_NONE;
        break;
    }
}

static void icon_cb(Widget w, XtPointer cd, XtPointer cb)
{
    MdiWin *m = cd;
    (void)cb;
    XtDestroyWidget(w);
    m->icon = NULL;
    XtManageChild(m->frame);
    mdi_raise(m);
}

static void min_cb(Widget w, XtPointer cd, XtPointer cb)
{
    MdiWin *m = cd;
    Dimension dh;
    int n = 0;
    WidgetList kids;
    Cardinal nk, i;
    (void)w; (void)cb;
    if (m->icon) return;
    XtVaGetValues(desktop, XmNheight, &dh, XmNchildren, &kids,
                  XmNnumChildren, &nk, NULL);
    for (i = 0; i < nk; i++)
        if (XtIsManaged(kids[i]) && !strcmp(XtName(kids[i]), "mdiIcon")) n++;
    XtUnmanageChild(m->frame);
    m->icon = XtVaCreateManagedWidget("mdiIcon", xmPushButtonWidgetClass,
                                      desktop,
                                      XmNx, (Position)(8 + n * 170),
                                      XmNy, (Position)(dh - 36),
                                      XmNwidth, (Dimension)160,
                                      XmNrecomputeSize, False,
                                      XtVaTypedArg, XmNlabelString, XmRString,
                                      m->name, (int)strlen(m->name) + 1,
                                      NULL);
    XtAddCallback(m->icon, XmNactivateCallback, icon_cb, m);
}

static void max_cb(Widget w, XtPointer cd, XtPointer cb)
{
    MdiWin *m = cd;
    (void)w; (void)cb;
    if (!m->maximized) {
        Dimension dw, dh;
        XtVaGetValues(m->frame, XmNx, &m->sx, XmNy, &m->sy, XmNwidth, &m->sw,
                      XmNheight, &m->sh, NULL);
        XtVaGetValues(desktop, XmNwidth, &dw, XmNheight, &dh, NULL);
        m->maximized = 1;
        XtVaSetValues(m->frame, XmNx, 0, XmNy, 0, XmNwidth, dw, XmNheight, dh,
                      NULL);
    } else {
        m->maximized = 0;
        XtVaSetValues(m->frame, XmNx, m->sx, XmNy, m->sy, XmNwidth, m->sw,
                      XmNheight, m->sh, NULL);
    }
    mdi_raise(m);
}

static void close_cb(Widget w, XtPointer cd, XtPointer cb)
{
    MdiWin *m = cd;
    (void)w; (void)cb;
    if (m->close_cb) m->close_cb(m, m->data);
    else mdi_destroy(m);
}

static void frame_destroyed(Widget w, XtPointer cd, XtPointer cb)
{
    (void)w; (void)cb;
    free(cd);
}

static Widget small_button(Widget parent, const char *label,
                           XtCallbackProc cb, MdiWin *m)
{
    Widget b = XtVaCreateManagedWidget("mdiButton", xmPushButtonWidgetClass,
                                       parent,
                                       XmNmarginWidth, 2, XmNmarginHeight, 0,
                                       XmNshadowThickness, 1,
                                       XmNhighlightThickness, 0,
                                       XmNtraversalOn, False,
                                       XtVaTypedArg, XmNlabelString, XmRString,
                                       label, (int)strlen(label) + 1, NULL);
    XtAddCallback(b, XmNactivateCallback, cb, m);
    return b;
}

MdiWin *mdi_create(const char *title, int x, int y, int w, int h,
                   void (*cb)(MdiWin *, void *), void *data)
{
    MdiWin *m = calloc(1, sizeof *m);
    Display *dpy = XtDisplay(toplevel);

    if (!cur_move) {
        cur_move = XCreateFontCursor(dpy, XC_fleur);
        cur_size = XCreateFontCursor(dpy, XC_bottom_right_corner);
    }
    m->close_cb = cb;
    m->data = data;
    strlcpy0(m->name, title, sizeof m->name);

    m->frame = XtVaCreateWidget("mdiFrame", xmFormWidgetClass, desktop,
                                XmNx, (Position)x, XmNy, (Position)y,
                                XmNwidth, (Dimension)w, XmNheight, (Dimension)h,
                                XmNshadowThickness, 2,
                                XmNshadowType, XmSHADOW_OUT,
                                XmNmarginWidth, BORDER - 2,
                                XmNmarginHeight, BORDER - 2,
                                XmNresizePolicy, XmRESIZE_NONE,
                                NULL);
    XtAddCallback(m->frame, XmNdestroyCallback, frame_destroyed, m);

    m->titlebar = XtVaCreateManagedWidget("mdiTitleBar", xmFormWidgetClass,
                                          m->frame,
                                          XmNtopAttachment, XmATTACH_FORM,
                                          XmNleftAttachment, XmATTACH_FORM,
                                          XmNrightAttachment, XmATTACH_FORM,
                                          XmNshadowThickness, 1,
                                          XmNshadowType, XmSHADOW_IN,
                                          NULL);
    m->bclose = small_button(m->titlebar, "X", close_cb, m);
    XtVaSetValues(m->bclose, XmNrightAttachment, XmATTACH_FORM,
                  XmNtopAttachment, XmATTACH_FORM,
                  XmNbottomAttachment, XmATTACH_FORM, NULL);
    m->bmax = small_button(m->titlebar, "O", max_cb, m);
    XtVaSetValues(m->bmax, XmNrightAttachment, XmATTACH_WIDGET,
                  XmNrightWidget, m->bclose,
                  XmNtopAttachment, XmATTACH_FORM,
                  XmNbottomAttachment, XmATTACH_FORM, NULL);
    m->bmin = small_button(m->titlebar, "_", min_cb, m);
    XtVaSetValues(m->bmin, XmNrightAttachment, XmATTACH_WIDGET,
                  XmNrightWidget, m->bmax,
                  XmNtopAttachment, XmATTACH_FORM,
                  XmNbottomAttachment, XmATTACH_FORM, NULL);
    m->title = XtVaCreateManagedWidget("mdiTitle", xmLabelWidgetClass,
                                       m->titlebar,
                                       XmNleftAttachment, XmATTACH_FORM,
                                       XmNrightAttachment, XmATTACH_WIDGET,
                                       XmNrightWidget, m->bmin,
                                       XmNtopAttachment, XmATTACH_FORM,
                                       XmNbottomAttachment, XmATTACH_FORM,
                                       XmNalignment, XmALIGNMENT_BEGINNING,
                                       XmNmarginHeight, 1,
                                       XtVaTypedArg, XmNlabelString, XmRString,
                                       title, (int)strlen(title) + 1, NULL);
    XtAddEventHandler(m->title, ButtonPressMask | ButtonReleaseMask |
                      Button1MotionMask, False, title_event, m);
    XtAddEventHandler(m->frame, ButtonPressMask | ButtonReleaseMask |
                      Button1MotionMask, False, border_event, m);

    m->work = XtVaCreateManagedWidget("mdiWork", xmFormWidgetClass, m->frame,
                                      XmNtopAttachment, XmATTACH_WIDGET,
                                      XmNtopWidget, m->titlebar,
                                      XmNtopOffset, 2,
                                      XmNleftAttachment, XmATTACH_FORM,
                                      XmNrightAttachment, XmATTACH_FORM,
                                      XmNbottomAttachment, XmATTACH_FORM,
                                      NULL);
    return m;
}

void mdi_show(MdiWin *m)
{
    XtManageChild(m->frame);
    if (XtIsRealized(m->title)) {
        XDefineCursor(XtDisplay(m->title), XtWindow(m->title), cur_move);
        XDefineCursor(XtDisplay(m->frame), XtWindow(m->frame), cur_size);
    }
    mdi_raise(m);
}

void mdi_set_title(MdiWin *m, const char *title)
{
    XmString s = XmStringCreateLocalized((char *)title);
    XtVaSetValues(m->title, XmNlabelString, s, NULL);
    XmStringFree(s);
    strlcpy0(m->name, title, sizeof m->name);
    if (m->icon) {
        s = XmStringCreateLocalized((char *)title);
        XtVaSetValues(m->icon, XmNlabelString, s, NULL);
        XmStringFree(s);
    }
}

void mdi_destroy(MdiWin *m)
{
    if (m->icon) XtDestroyWidget(m->icon);
    XtDestroyWidget(m->frame);   /* frees m via destroy callback */
}
