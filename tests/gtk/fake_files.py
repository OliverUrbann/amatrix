"""A file manager's stand-in for the drag-and-drop test: a small window whose
content can be dragged as a file.   python3 fake_files.py FILE X Y"""
import sys

import gi
gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
from gi.repository import Gdk, Gio, Gtk  # noqa: E402

w = Gtk.Window(title="files", type=Gtk.WindowType.POPUP)
b = Gtk.EventBox()
b.add(Gtk.Label(label="drag me"))
b.drag_source_set(Gdk.ModifierType.BUTTON1_MASK, [], Gdk.DragAction.COPY)
b.drag_source_add_uri_targets()
b.connect("drag-data-get", lambda _w, _c, data, _i, _t: data.set_uris([Gio.File.new_for_path(sys.argv[1]).get_uri()]))
w.add(b)
w.set_default_size(120, 80)
w.move(int(sys.argv[2]), int(sys.argv[3]))
w.show_all()
Gtk.main()
