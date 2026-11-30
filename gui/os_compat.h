/* Per-system definitions for the GUI, so the code itself stays free of #ifdef.
 * AmigaOS 3 (m68k, libnix) is the reference; MorphOS and AmigaOS 4 differ
 * in a few names and headers. */
#ifndef AMX_OS_COMPAT_H
#define AMX_OS_COMPAT_H

#include <exec/types.h>
#include <dos/dos.h>

/* type of LocaleBase as proto/locale.h declares it */
#if defined(__MORPHOS__) || defined(__amigaos4__)
#define LOCALEBASE_T struct Library
#else
#define LOCALEBASE_T struct LocaleBase
#endif

#ifdef __amigaos4__
#include <dos/obsolete.h>     /* ACCESS_READ, Seek, DeleteFile ... (OS 4 renamed them) */
/* OS 4 calls libraries through interfaces; libauto opens the standard ones,
 * muimaster.library is opened by us */
struct MUIMasterIFace;
#define MUI_IFACE_DEFINE struct MUIMasterIFace *IMUIMaster
#define MUI_IFACE_GET()  (IMUIMaster = (struct MUIMasterIFace *)GetInterface(MUIMasterBase, "main", 1, NULL))
#else
#define MUI_IFACE_DEFINE extern int amx_no_iface
#define MUI_IFACE_GET()  ((void)0)
#endif

/* MUI's raw ARGB pictures (ESC A) want 16-byte aligned data; m68k a.out
 * objects can align to at most 8 (heap pictures: alpha_new() aligns them) */
#ifdef __mc68000__
#define ALPHA_ALIGN __attribute__((aligned(8)))
#else
#define ALPHA_ALIGN __attribute__((aligned(16)))
#endif

/* MUIM_List_Redraw with MUIV_List_Redraw_All: on MorphOS (MUI 4) the list
 * then stays blank (rows there, nothing drawn) as soon as its active row
 * moves; redrawn entry by entry it does not (list_redraw_each, mui_util.c) */
#ifdef __MORPHOS__
#define LIST_REDRAW_ALL(list) list_redraw_each(list)
#else
#define LIST_REDRAW_ALL(list) DoMethod(list, MUIM_List_Redraw, MUIV_List_Redraw_All)
#endif

/* OpenWorkbenchObject() starts a file's tool like a double-click; MorphOS'
 * (Ambient) starts it without the file (MultiView stays empty), there the
 * tool gets it from the shell */
#ifdef __MORPHOS__
#define WB_OPENS_FILES 0
#else
#define WB_OPENS_FILES 1
#endif

/* MUIA_List_Quiet: on MorphOS (MUI 4) a List switched quiet and back stays
 * empty on screen (rows there, nothing drawn), so it is left out there */
#ifdef __MORPHOS__
#define LIST_QUIET(list, on) ((void)(list))
#else
#define LIST_QUIET(list, on) set(list, MUIA_List_Quiet, on)
#endif

/* NList text: ESC P[RRGGBB] is an RGB colour for MUI 5's NList (OS 3, OS 4);
 * MorphOS' NList takes the number for a pen number (some palette colour,
 * yellow on a white skin), so there such lines keep the skin's text pen */
#ifdef __MORPHOS__
#define NLIST_RGB_PENS 0
#else
#define NLIST_RGB_PENS 1
#endif

/* openurl.library: called directly where its calls work (OS 3, MorphOS);
 * on OS 4 (68k library on PowerPC) the OpenURL command of the same package */
#if defined(__MORPHOS__)
#include <proto/openurl.h>
#define OPENURL_LIBRARY 1
#elif defined(__amigaos4__)
#define OPENURL_LIBRARY 0
#define URL_OpenA(url, tags) ((void)(url), (void)(tags), 0UL)    /* not called there */
#else
#include "openurl_inline.h"
#define OPENURL_LIBRARY 1
#endif

#endif
