"""A stand-in for onboard docked at the bottom edge with "shrink work area":
a dock window of the keyboard's size that reserves the strip with
_NET_WM_STRUT_PARTIAL, as onboard does.  (onboard itself does not set its
struts under Xvfb without an accessibility bus.)

    python3 fake_keyboard.py HEIGHT
"""
import sys

import gi
gi.require_version("Gtk", "3.0")
gi.require_version("Gdk", "3.0")
from gi.repository import Gdk, Gtk  # noqa: E402

h = int(sys.argv[1]) if len(sys.argv) > 1 else 400
scr = Gdk.Screen.get_default()
sw, sh = scr.get_width(), scr.get_height()
win = Gtk.Window(title="Keyboard")
win.set_type_hint(Gdk.WindowTypeHint.DOCK)
win.set_decorated(False)
win.set_default_size(sw, h)
win.move(0, sh - h)
lbl = Gtk.Label(label="Bildschirmtastatur")
win.add(lbl)
win.realize()
gw = win.get_window()
from gi.repository import GdkX11  # noqa: E402,F401
import ctypes  # noqa: E402
# struts through Xlib: GDK3 has no API for them; use the xprop tool after mapping
win.show_all()
import subprocess  # noqa: E402
xid = gw.get_xid()
subprocess.run(["xprop", "-id", str(xid), "-f", "_NET_WM_STRUT_PARTIAL", "32c", "-set", "_NET_WM_STRUT_PARTIAL",
                f"0,0,0,{h},0,0,0,0,0,0,0,{sw - 1}"])
subprocess.run(["xprop", "-id", str(xid), "-f", "_NET_WM_STRUT", "32c", "-set", "_NET_WM_STRUT", f"0,0,0,{h}"])
Gtk.main()
