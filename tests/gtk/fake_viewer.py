"""The program that opens files in the GUI test: notes the path, shows a window
with the file's name for a few seconds.   python3 fake_viewer.py LIST FILE"""
import os
import sys

import gi
gi.require_version("Gtk", "3.0")
from gi.repository import GLib, Gtk  # noqa: E402

with open(sys.argv[1], "a") as f:
    f.write(sys.argv[2] + "\n")
w = Gtk.Window(title=os.path.basename(sys.argv[2]))
w.set_default_size(300, 120)
w.set_accept_focus(False)
w.set_focus_on_map(False)
w.show_all()
GLib.timeout_add_seconds(6, Gtk.main_quit)
Gtk.main()
