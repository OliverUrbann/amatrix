# Changelog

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
