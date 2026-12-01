# Changelog

## 0.3.7 (1.12.2026)

- One archive for all systems: the drawer holds Amatrix_OS3 (68k),
  Amatrix_OS4 and Amatrix_MorphOS, each with its icon; catalogs, guides
  and readme are shared. tools/amiga-package/make-gui-package.sh builds it
  by default (TARGET=amiga/mos/os4 still make a package for one system).
- Amatrix takes its own icon (AppIcon, tool type LANGUAGE) by the name it
  was started under, from the Workbench or the shell, so it may be renamed;
  "Amatrix" stays the fallback. The DEBUG log names the icon used.
- Readme and guides: requirements per system, installation with the
  three programs.

## 0.3.6 (1.12.2026)

- The settings window was taller than needed (up to the full screen on
  smaller screens): the keyword and ignored-user lists had no height of
  their own and took what MUI gave them. They show four lines now, which
  fixes the window's height; it also has a new window ID, so a size
  remembered from 0.3.4 or 0.3.5 is not used.
- Fixed: opening the settings before the first login (no server known
  yet) crashed Amatrix: the network calls went to a process that did not
  exist. All amx_async_* calls now return -1 without one.

## 0.3.5 (1.12.2026)

- The settings window is split into tabs (notifications, chat, privacy,
  startup and look) instead of all groups one below the other; it was
  taller than the screen and needed scrolling.
- New ARexx command SETTINGS [PAGE]: opens the settings window on a tab.

## 0.3.4 (30.11.2026)

- Links open with a click on their underlined text, not only on the globe
  button after it; also on the wrapped rows of a long link. NList reports
  the clicked character (MUIM_NList_TestPos), which is mapped to the link.
- Fixed (OS 4): links opened nothing; OS 4 has neither openurl.library nor
  an OpenURL command, but its own C:URLOpen (URL prefs), which is now used
  (OpenURL still as a fallback).
- New ARexx command LINKHIT (for the GUI test): probes the message list
  like mouse clicks and reports which links would open.

## 0.3.3 (30.11.2026)

- Errors at startup (MUI missing, MUI interface could not be created) now
  also show in a requester: started from Workbench there is no console for
  the text. A chat window that cannot be opened (for example BetterString.mcc
  missing) gives a requester instead of nothing (issue #1).
- A "read by" line no longer counts as the message above it: reply, quote,
  react and the like stay off while it is marked.
- The room list is no longer refilled when only the rooms' contents change
  (new message, room setting): only the changed rows are redrawn. On MorphOS
  it flickered several times after each change of a room setting.
- Fixed (MorphOS): "read by" lines were coloured by chance (yellow on a white
  skin); MorphOS' NList takes the RGB code for a pen number, so there they
  keep the skin's text colour.
- Fixed (MorphOS): links opened nothing; openurl.library is now called
  directly, as on OS 3, instead of the OpenURL command.

## 0.3.2 (23.11.2026)

- Fixed (MorphOS): opened pictures and files stayed empty in MultiView.
  Ambient's `OpenWorkbenchObject()` starts the tool without the file; on
  MorphOS the tool is now started from the shell with it.

## 0.3.1 (22.11.2026)

- Fixed (MorphOS): the room list went blank (entries there, no text) once a
  room picture had arrived and the marked row moved, for example after
  opening a chat with a double-click or with the cursor keys. MorphOS' List
  stays blank after `MUIM_List_Redraw` with `MUIV_List_Redraw_All`; there the
  entries are now redrawn one by one.
- Fixed: an invitation to a room without a picture of its own showed the
  picture of the person who invited (now only for direct chats).

## 0.3 (21.11.2026)

- New: versions for MorphOS and AmigaOS 4 (PowerPC), `make TARGET=mos` /
  `make TARGET=os4`.
- Fixed: when more than 20 messages arrived in a room between two sync
  rounds (for example after a while offline), the older ones were missing.
  The server leaves them out of a "limited" timeline; Amatrix now fetches
  the gap from `prev_batch`.
- Fixed (MorphOS): room list entries without text; a room twice in the list
  and another one missing; the network process did not start; marking a
  message crashed.
- Fixed (MorphOS, AmigaOS 4): the login window opened far too small; gaps
  between the strips of picture previews; a reaction could crash (AmigaOS 4).

## 0.2 (15.11.2026)

- Fixed: login failed with `HTTP 400 M_NOT_JSON Body is not a valid JSON document`
  (or `Content not JSON`) when the password contains an umlaut or another
  non-ASCII character. Amatrix sent the password in the Amiga character set
  instead of UTF-8. The same for signing out other sessions.
- Fixed: a reply showed "(an older message)" instead of the quote when it was
  loaded before the message it answers. Replies from clients that put the
  relation outside the encryption are now recognised.
- Fixed: picture lines in the chat read `[_Picture ...: name]`.
- New drawer, program, readme and guide icons.

## 0.1 (14.11.2026)

- First release.
