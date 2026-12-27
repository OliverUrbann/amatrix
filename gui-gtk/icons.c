/* icons.c - our own pictures for the buttons: the motifs and colours of the
 * Amiga client's tool bar, but drawn as shapes, so they are smooth in any
 * size and all of one kind.  Drawn on a field of 32 x 32.  Also the program's
 * icon: the Amiga icon's two speech bubbles with [m].
 */
#include <cairo.h>
#include <glib.h>
#include <string.h>
#include "icons.h"
#include <math.h>

#define INK   0x2b2b2b
#define BLUE  0x3b67a2
#define GREEN 0x4f9d4f
#define SKIN  0xffb7a5
#define WHITE 0xffffff
#define RED   0xd8342a
#define LINE  1.7

static void rgb(cairo_t *c, unsigned v) { cairo_set_source_rgb(c, (v >> 16 & 255) / 255.0, (v >> 8 & 255) / 255.0, (v & 255) / 255.0); }

static void shape(cairo_t *c, unsigned fill)          /* the path: filled, with the outline */
{
    rgb(c, fill);
    cairo_fill_preserve(c);
    rgb(c, INK);
    cairo_stroke(c);
}

static void rounded(cairo_t *c, double x, double y, double w, double h, double r)
{
    cairo_new_sub_path(c);
    cairo_arc(c, x + w - r, y + r, r, -G_PI / 2, 0);
    cairo_arc(c, x + w - r, y + h - r, r, 0, G_PI / 2);
    cairo_arc(c, x + r, y + h - r, r, G_PI / 2, G_PI);
    cairo_arc(c, x + r, y + r, r, G_PI, 1.5 * G_PI);
    cairo_close_path(c);
}

static void disc(cairo_t *c, double x, double y, double r) { cairo_new_sub_path(c); cairo_arc(c, x, y, r, 0, 2 * G_PI); }

static void poly(cairo_t *c, const double *p, int n)
{
    int i;
    cairo_move_to(c, p[0], p[1]);
    for (i = 1; i < n; i++) cairo_line_to(c, p[2 * i], p[2 * i + 1]);
    cairo_close_path(c);
}

static void line(cairo_t *c, double x1, double y1, double x2, double y2, double w, unsigned v)
{
    cairo_save(c);
    cairo_set_line_width(c, w);
    rgb(c, v);
    cairo_move_to(c, x1, y1);
    cairo_line_to(c, x2, y2);
    cairo_stroke(c);
    cairo_restore(c);
}

static void plus(cairo_t *c)                          /* "new, add": lower right */
{
    disc(c, 24.5, 24.5, 6.2);
    shape(c, GREEN);
    line(c, 21.2, 24.5, 27.8, 24.5, 2.4, WHITE);
    line(c, 24.5, 21.2, 24.5, 27.8, 2.4, WHITE);
}

static void person(cairo_t *c, double x, double y, double k, unsigned coat)
{
    cairo_new_path(c);
    cairo_move_to(c, x - 9 * k, y + 13 * k);
    cairo_curve_to(c, x - 9 * k, y + 3 * k, x - 5 * k, y + 1 * k, x, y + 1 * k);
    cairo_curve_to(c, x + 5 * k, y + 1 * k, x + 9 * k, y + 3 * k, x + 9 * k, y + 13 * k);
    cairo_close_path(c);
    shape(c, coat);
    disc(c, x, y - 4 * k, 5.6 * k);
    shape(c, SKIN);
}

static void clip_path(cairo_t *c)
{
    cairo_new_path(c);
    cairo_move_to(c, 21.5, 9.5);
    cairo_line_to(c, 21.5, 21);
    cairo_arc(c, 16, 21, 5.5, 0, G_PI);
    cairo_line_to(c, 10.5, 8.5);
    cairo_arc(c, 14.2, 8.5, 3.7, G_PI, 0);
    cairo_line_to(c, 17.9, 20);
    cairo_arc(c, 16, 20, 1.9, 0, G_PI);
    cairo_line_to(c, 14.1, 11);
}

/* ink: the theme's text colour, for the pictures that are only lines */
static void draw(cairo_t *c, const char *n, unsigned ink)
{
    int i;
    if (!strcmp(n, "newchat")) {
        cairo_new_path(c);                            /* a speech bubble */
        cairo_move_to(c, 8, 21);
        cairo_line_to(c, 6.5, 27.5);
        cairo_line_to(c, 14, 22);
        cairo_line_to(c, 25, 22);
        cairo_arc_negative(c, 25, 18, 4, G_PI / 2, 0);
        cairo_line_to(c, 29, 8);
        cairo_arc_negative(c, 25, 8, 4, 0, -G_PI / 2);
        cairo_line_to(c, 7, 4);
        cairo_arc_negative(c, 7, 8, 4, -G_PI / 2, G_PI);
        cairo_line_to(c, 3, 17);
        cairo_arc_negative(c, 7, 17, 4, G_PI, G_PI / 2 + .3);
        cairo_close_path(c);
        shape(c, WHITE);
        for (i = 0; i < 3; i++) { disc(c, 9.5 + 6.5 * i, 12.5, 1.9); rgb(c, BLUE); cairo_fill(c); }
        plus(c);
    } else if (!strcmp(n, "newroom")) {
        person(c, 20.5, 11.5, .82, GREEN);
        person(c, 10.5, 14, .92, BLUE);
        plus(c);
    } else if (!strcmp(n, "menu")) {
        for (i = 0; i < 3; i++) line(c, 6, 8.5 + 7.5 * i, 26, 8.5 + 7.5 * i, 3.4, ink);
    } else if (!strcmp(n, "up")) {
        static const double p[] = { 16, 4, 27, 15.5, 20.5, 15.5, 20.5, 27.5, 11.5, 27.5, 11.5, 15.5, 5, 15.5 };
        poly(c, p, 7);
        shape(c, BLUE);
    } else if (!strcmp(n, "reply")) {
        cairo_new_path(c);
        cairo_move_to(c, 3.5, 13);
        cairo_line_to(c, 13.5, 4);
        cairo_line_to(c, 13.5, 9);
        cairo_curve_to(c, 23, 9, 28.5, 14.5, 28.5, 26.5);
        cairo_curve_to(c, 25, 19.5, 21, 17.2, 13.5, 17.2);
        cairo_line_to(c, 13.5, 22);
        cairo_close_path(c);
        shape(c, BLUE);
    } else if (!strcmp(n, "edit")) {
        static const double body[] = { 21.5, 4.5, 27.5, 10.5, 12, 26, 6, 20 }, tip[] = { 6, 20, 12, 26, 4, 28 },
                            end[] = { 21.5, 4.5, 27.5, 10.5, 24.6, 13.4, 18.6, 7.4 };
        poly(c, body, 4); shape(c, 0xffd648);
        poly(c, end, 4); shape(c, 0xe88a8a);
        poly(c, tip, 3); shape(c, 0xf3dcc0);
        disc(c, 5.2, 26.8, 1.3); rgb(c, INK); cairo_fill(c);
    } else if (!strcmp(n, "trash")) {
        static const double can[] = { 7.5, 10.5, 24.5, 10.5, 22.8, 28, 9.2, 28 };
        rounded(c, 12.5, 3.5, 7, 5, 1.5); shape(c, 0xd0d0d0);
        poly(c, can, 4); shape(c, 0xc4c8cc);
        rounded(c, 5, 6.5, 22, 4.2, 1.4); shape(c, 0xe0e3e6);
        for (i = 0; i < 3; i++) line(c, 12.3 + 3.7 * i, 14.5, 12.7 + 3.3 * i, 24.5, 1.7, 0x55595d);
    } else if (!strcmp(n, "react")) {
        disc(c, 14, 14, 10.8);
        shape(c, 0xffd648);
        disc(c, 10.3, 11.3, 1.6); rgb(c, INK); cairo_fill(c);
        disc(c, 17.7, 11.3, 1.6); rgb(c, INK); cairo_fill(c);
        cairo_new_path(c);
        cairo_arc(c, 14, 14.3, 5.6, .35, G_PI - .35);
        cairo_set_line_width(c, 2);
        cairo_stroke(c);
        cairo_set_line_width(c, LINE);
        plus(c);
    } else if (!strcmp(n, "attach")) {
        cairo_translate(c, 16, 16);
        cairo_rotate(c, .6);
        cairo_translate(c, -16, -15.6);
        clip_path(c); cairo_set_line_width(c, 3); rgb(c, ink); cairo_stroke(c);
        clip_path(c); cairo_set_line_width(c, 1); rgb(c, 0x7d9cc4); cairo_stroke(c);
    } else if (!strcmp(n, "invite")) {
        person(c, 14, 14.5, 1.08, BLUE);
        plus(c);
    } else if (!strcmp(n, "info")) {
        disc(c, 16, 16, 12);
        shape(c, BLUE);
        disc(c, 16, 10, 2); rgb(c, WHITE); cairo_fill(c);
        line(c, 16, 15.2, 16, 22.6, 3.6, WHITE);
    } else {                                          /* leave: through the door */
        static const double arrow[] = { 13, 13.6, 21, 13.6, 21, 9, 29.5, 16, 21, 23, 21, 18.4, 13, 18.4 };
        rounded(c, 4, 3.5, 15, 25, 1.5); shape(c, 0xaa907c);
        disc(c, 7.8, 16, 1.3); rgb(c, INK); cairo_fill(c);
        poly(c, arrow, 7); shape(c, RED);
    }
}

cairo_surface_t *own_icon(const char *name, int size, int scale, unsigned ink)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size * scale, size * scale);
    cairo_t *c = cairo_create(s);
    cairo_scale(c, size * scale / 32.0, size * scale / 32.0);
    cairo_set_line_width(c, LINE);
    cairo_set_line_join(c, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND);
    draw(c, name, ink);
    cairo_destroy(c);
    cairo_surface_set_device_scale(s, scale, scale);
    return s;
}

static void bubble(cairo_t *c, double x, double y, double w, double h, double r, double t1, double t2, double tx, double ty)
{
    cairo_new_path(c);                                /* the tail: from t1 to t2 on the lower edge, tip at tx, ty */
    cairo_arc(c, x + w - r, y + r, r, -G_PI / 2, 0);
    cairo_arc(c, x + w - r, y + h - r, r, 0, G_PI / 2);
    cairo_line_to(c, t2, y + h);
    cairo_line_to(c, tx, ty);
    cairo_line_to(c, t1, y + h);
    cairo_arc(c, x + r, y + h - r, r, G_PI / 2, G_PI);
    cairo_arc(c, x + r, y + r, r, G_PI, 1.5 * G_PI);
    cairo_close_path(c);
}

/* unread: with a red dot */
cairo_surface_t *program_icon(int size, int unread)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t *c = cairo_create(s);
    int small = size < 30;
    cairo_scale(c, size / 32.0, size / 32.0);
    cairo_set_line_join(c, CAIRO_LINE_JOIN_ROUND);
    cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(c, small ? 2 : 1.5);
    bubble(c, 9.5, 2.2, 21, 14.5, 4, 22, 27, 28.5, 22.5);
    shape(c, BLUE);
    bubble(c, 1.5, 9, 23.5, 16, 4.2, 5, 11, 4.5, 30.3);
    shape(c, WHITE);
    rgb(c, BLUE);                                     /* the m */
    cairo_set_line_width(c, small ? 2.6 : 2.1);
    cairo_new_path(c);
    cairo_move_to(c, 9, 20.6);
    cairo_line_to(c, 9, 14);
    cairo_move_to(c, 9, 16.2);
    cairo_curve_to(c, 9.4, 13.2, 13.2, 13.2, 13.2, 16.2);
    cairo_line_to(c, 13.2, 20.6);
    cairo_move_to(c, 13.2, 16.2);
    cairo_curve_to(c, 13.6, 13.2, 17.4, 13.2, 17.4, 16.2);
    cairo_line_to(c, 17.4, 20.6);
    cairo_stroke(c);
    if (!small) {                                     /* its brackets: too much for a tiny picture */
        rgb(c, INK);
        cairo_set_line_width(c, 1.5);
        cairo_move_to(c, 6.4, 12); cairo_line_to(c, 4.8, 12); cairo_line_to(c, 4.8, 22.2); cairo_line_to(c, 6.4, 22.2);
        cairo_move_to(c, 20.1, 12); cairo_line_to(c, 21.7, 12); cairo_line_to(c, 21.7, 22.2); cairo_line_to(c, 20.1, 22.2);
        cairo_stroke(c);
    }
    if (unread) {
        cairo_set_line_width(c, 1.6);
        disc(c, 25, 25, small ? 6.2 : 5.6);
        rgb(c, RED);
        cairo_fill_preserve(c);
        rgb(c, WHITE);
        cairo_stroke(c);
    }
    cairo_destroy(c);
    return s;
}
