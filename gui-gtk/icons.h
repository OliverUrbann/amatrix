/* icons.h - pictures drawn by the program itself (icons.c) */
#ifndef AMX_ICONS_H
#define AMX_ICONS_H
#include <cairo.h>
cairo_surface_t *own_icon(const char *name, int size, int scale, unsigned ink);      /* a button's */
cairo_surface_t *program_icon(int size, int unread);
#endif
