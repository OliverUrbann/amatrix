"""A stand-in for the desktop's notification service in the GUI test.

    python3 fake_desktop.py STATE.json        (on the test's own session bus)

Counts the notifications in STATE.json ({"n", "open": {id: ...}, "apps", ...})
and does what a user would: SIGUSR1 = a tap on the newest one.
"""
import json
import os
import signal
import sys

from gi.repository import Gio, GLib

XML = """<node><interface name="org.freedesktop.Notifications">
<method name="Notify"><arg type="s" direction="in"/><arg type="u" direction="in"/><arg type="s" direction="in"/>
<arg type="s" direction="in"/><arg type="s" direction="in"/><arg type="as" direction="in"/><arg type="a{sv}" direction="in"/>
<arg type="i" direction="in"/><arg type="u" direction="out"/></method>
<method name="CloseNotification"><arg type="u" direction="in"/></method>
<method name="GetCapabilities"><arg type="as" direction="out"/></method>
<method name="GetServerInformation"><arg type="s" direction="out"/><arg type="s" direction="out"/>
<arg type="s" direction="out"/><arg type="s" direction="out"/></method>
<signal name="ActionInvoked"><arg type="u"/><arg type="s"/></signal>
<signal name="NotificationClosed"><arg type="u"/><arg type="u"/></signal>
</interface></node>"""
PATH = "/org/freedesktop/Notifications"
NAME = "org.freedesktop.Notifications"
state = {"n": 0, "open": {}, "apps": [], "last": 0}
bus = None


def save():
    tmp = sys.argv[1] + ".new"
    with open(tmp, "w") as f:
        json.dump(state, f)
    os.replace(tmp, sys.argv[1])


def call(conn, sender, path, iface, method, args, inv):
    a = args.unpack()
    if method == "Notify":
        app, replaces, _icon, title, body, actions = a[:6]
        state["n"] += 1
        nid = replaces if str(replaces) in state["open"] else state["n"]
        state["open"][str(nid)] = {"title": title, "body": body, "actions": actions}
        state["last"] = nid
        if app not in state["apps"]:
            state["apps"].append(app)
        inv.return_value(GLib.Variant("(u)", (nid,)))
    elif method == "CloseNotification":
        state["open"].pop(str(a[0]), None)
        conn.emit_signal(None, PATH, NAME, "NotificationClosed", GLib.Variant("(uu)", (a[0], 3)))
        inv.return_value(None)
    elif method == "GetCapabilities":
        inv.return_value(GLib.Variant("(as)", (["body", "body-markup", "actions"],)))
    else:
        inv.return_value(GLib.Variant("(ssss)", ("fake", "test", "1", "1.2")))
    save()


def acquired(conn, name):
    global bus
    bus = conn
    conn.register_object(PATH, Gio.DBusNodeInfo.new_for_xml(XML).interfaces[0], call, None, None)


def tap():
    bus.emit_signal(None, PATH, NAME, "ActionInvoked", GLib.Variant("(us)", (state["last"], "default")))
    return True


Gio.bus_own_name(Gio.BusType.SESSION, NAME, Gio.BusNameOwnerFlags.NONE, acquired, lambda *a: save(), None)
GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, signal.SIGUSR1, tap)
GLib.MainLoop().run()
