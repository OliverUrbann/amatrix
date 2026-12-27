#!/usr/bin/env python3
"""GUI test of the GTK client (gui-gtk/), invisible under Xvfb.

    tests/gtk/run_gtk.py [-v] [--part shared|own] [--target native|asan]

Builds build/TARGET/gtk/amatrix-gtk, starts a private Synapse (tests/server),
an Xvfb display of a tablet's size (800x1280) with the Xfce window manager,
and the client with its test socket (AMATRIX_TEST).

shared: the scenario of the Amiga GUI test (tests/gui/run_gui.py), check for
        check; the test socket takes the commands of the ARexx port.
own:    what is different here: login window, scrolling, small screen and
        on-screen keyboard, dialogs through their widgets, mouse on links,
        notifications, single instance, idle CPU, restart.

TAP lines in build/TARGET/gtk-test.log, screenshots in build/TARGET/gtk-shots/.
"""
import argparse, asyncio, os, shutil, signal, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(os.path.dirname(HERE))
for d in ("tests", "tests/server", "tests/gui", "tests/gtk"):
    sys.path.insert(0, os.path.join(TOP, d))
from server import TestServer, ensure_venv  # noqa: E402
from gtkclient import DISPLAY, GI_PY, GtkClient, ShortSleeps  # noqa: E402

W, H = 800, 1280


def geometry(g):
    return [int(x) for x in g.split()]


async def own_scenario(ctx, cl, srv, me):
    from nio import RoomCreateResponse
    check = ctx.check

    async def val(cmd):
        return (await cl.rexx(cmd))[1]

    async def when(cmd, want, secs=60):
        """the command's result once want(result), else None"""
        async def f():
            rc, r = await cl.rexx(cmd)
            return (r or "-") if rc == "0" and want(r) else None
        return await cl.until(f, secs)

    async def online(secs=120):
        return await when("STATUS", lambda r: r.startswith("Online"), secs)

    def mouse(x, y, button=1):
        subprocess.run(["xdotool", "mousemove", str(x), str(y), "click", str(button)], env=cl.env)

    # ---- login window
    await asyncio.sleep(1)
    wins = await val("WINDOWS")
    check("Anmelden" in wins, f"login window open ({wins!r})")
    await cl.shot("o00-login")
    await cl.rexx(f"LOGIN {srv.https_url} {me.localpart} wrong-password")
    v = await when("WGET login.text", lambda r: r and "..." not in r)
    check(v, f"wrong password: the login window says so ({v!r})")
    await cl.rexx(f"LOGIN {srv.https_url} {me.localpart} {me.password}")
    st = await online()
    check(st, f"online ({st})")
    check("Anmelden" not in await val("WINDOWS"), "login window closed after the login")

    p = await ctx.peer()
    await p.c.set_displayname("Alice")
    dm = await p.c.room_create(is_direct=True, invite=[me.user_id],
                               initial_state=[{"type": "m.room.encryption", "state_key": "",
                                               "content": {"algorithm": "m.megolm.v1.aes-sha2"}}])
    check(isinstance(dm, RoomCreateResponse), "peer: direct chat created")
    dm = dm.room_id
    room = await p.create_room(invite=[me.user_id], encrypted=True, name="Kaffeeklatsch")
    check(await when("STATUS", lambda r: "invites=2" in r, 120), "two invitations in the list")

    # an invitation answered with its buttons in the requester
    await cl.rexx("ACCEPT Alice")
    await cl.rexx("ACCEPT Kaffeeklatsch")
    ok = await p.wait(lambda: p.joined(dm, me.user_id) and p.joined(room, me.user_id), 120)
    check(ok, "peer sees the client in both rooms")
    for n in ("Alice", "Kaffeeklatsch"):              # an accepted invitation opens its chat
        await when(f"BUSY {n}", lambda r: True, 30)
        await cl.rexx(f"CLOSECHAT {n}")
    await p.refresh_devices(me.user_id)

    # ---- scrolling: more unread than one page, older pages above
    for i in range(1, 46):
        await p.c.room_send(room, "m.room.message", {"msgtype": "m.text", "body": f"Nachricht {i}"},
                            ignore_unverified_devices=True)
    await p.send(room, "Wer hat <Kuchen> & Kaffee mitgebracht? https://example.org/kuchen")
    v = await when("ROOMLINE Kaffeeklatsch", lambda r: "Kuchen" in r, 120)
    check(v and v.startswith("Alice: Wer hat <Kuchen>"), f"room list: special characters intact ({v!r})")
    await cl.shot("o03-roomlist")
    await cl.rexx("OPENCHAT Kaffeeklatsch")
    check(await when("BUSY Kaffeeklatsch", lambda r: r.startswith("0|"), 120), "history loaded")
    await asyncio.sleep(1)
    lines = (await val("TEXTS Kaffeeklatsch 200")).split("|")
    check(any("neue Nachrichten" in l for l in lines), "'neue Nachrichten' mark shown")
    check("Wer hat <Kuchen> & Kaffee mitgebracht? " in lines[-1] and "https://example.org/kuchen" in lines[-1],
          f"last line: special characters and link intact ({lines[-1]!r})")
    b = await val("BUSY Kaffeeklatsch")
    check("ungelesene" in b, f"note: more unread messages than loaded ({b!r})")
    b = await val("SCROLLPOS Kaffeeklatsch")
    check(geometry(b)[0] < 60, f"view at the mark at the top ({b})")
    check(await when("UNREAD Kaffeeklatsch", lambda r: r == "0"), "room marked as read")
    await cl.shot("o04-chat")
    await cl.rexx("SAY Kaffeeklatsch Ich! Mit **Sahne** und _Liebe_ 🍰")
    check(await p.wait_message(room, me.user_id, "Ich! Mit **Sahne** und _Liebe_ 🍰", 60), "peer got our message")
    v = await when("LASTLINE Kaffeeklatsch", lambda r: "Sahne" in r)
    check(v and "^bSahne^n" in v and "🍰" in v, f"own message shown, formatted ({v!r})")
    await p.send(room, "Lecker!")
    check(await when("LASTLINE Kaffeeklatsch", lambda r: "Lecker!" in r), "live message shown")
    await asyncio.sleep(0.5)
    check(await val("ATBOTTOM Kaffeeklatsch") == "1", "view follows the new message")
    await cl.rexx("SCROLLTOP Kaffeeklatsch")
    await asyncio.sleep(0.3)
    await p.send(room, "Noch was da?")
    await when("LASTLINE Kaffeeklatsch", lambda r: "Noch was" in r)
    b = await val("SCROLLPOS Kaffeeklatsch")
    check(geometry(b)[0] < 5, f"scrolled up: a new message does not move the view ({b})")
    for _ in range(4):
        rc, _r = await cl.rexx("OLDER Kaffeeklatsch")
        if rc != "0":
            break
        await when("BUSY Kaffeeklatsch", lambda r: r.startswith("0|"))
    lines = (await val("TEXTS Kaffeeklatsch 200")).split("|")
    nums = [int(l.rsplit(" ", 1)[1]) for l in lines if "Nachricht " in l and l.rsplit(" ", 1)[1].isdigit()]
    check(nums == list(range(1, 46)), f"older pages loaded, in order, none twice ({len(nums)})")
    check((await val("BUSY Kaffeeklatsch")).split("|")[1] == "1", "start of the chat reached")
    b = await val("SCROLLPOS Kaffeeklatsch")
    v, up, pg = geometry(b)
    check(v > 0 and v + pg < up - 8, f"older messages came in above, the view stayed on what it showed ({b})")

    # ---- a click with the mouse on a link: the browser gets it
    await p.send(dm, "Schau: https://example.org/a_b?x=1&y=2 - nett")
    await cl.rexx("OPENCHAT Alice")
    check(await when("LASTLINE Alice", lambda r: "nett" in r), "direct chat shows the message")
    await when("GEOM Alice", lambda g: geometry(g)[2] >= W - 20, 10)
    await asyncio.sleep(0.5)
    n = len((await val("LINKS Alice")).split())
    pos = geometry(await val(f"LINKPOS Alice {n - 1}"))
    mouse(pos[0], pos[1])

    async def browser():
        return os.path.exists(cl.opened) and "https://example.org/a_b?x=1&y=2" in open(cl.opened).read().split()
    check(await cl.until(browser, 10), f"a tap on the link opens it in the browser ({pos})")

    # ---- long press and right click: the menus of a message and a room
    async def xdo(*a):
        subprocess.run(["xdotool", *map(str, a)], env=cl.env)
        await asyncio.sleep(0.4)

    def x11(*a):
        return subprocess.run(a[:1] + ("-display", DISPLAY) + a[1:], capture_output=True, text=True).stdout

    def menus():                                       # how many menus are open
        ids = [l.split()[0] for l in x11("xwininfo", "-root", "-children").splitlines() if l.strip().startswith("0x")]
        return sum("_MENU" in x11("xprop", "-id", i, "_NET_WM_WINDOW_TYPE") and "IsViewable" in x11("xwininfo", "-id", i)
                   for i in ids)
    x, y, w_, h_ = geometry(await val("ROWPOS Alice nett"))
    await xdo("mousemove", x + 20, y + h_ // 2, "click", 3)
    check(menus() == 1, f"right click on a message: its menu ({menus()})")
    await xdo("key", "Escape")
    await xdo("mousemove", x + 20, y + h_ // 2, "mousedown", 1)
    await asyncio.sleep(1.2)
    await xdo("mouseup", 1)
    check(menus() == 1, f"long press on a message: its menu, still open after lifting the finger ({menus()})")
    await xdo("key", "Escape")
    check(menus() == 0, "Escape closes it")

    # ---- the buttons look the same in every icon theme; holding one tells its name
    def bar():
        gx = tools
        return subprocess.run(["convert", os.path.join(cl.shots, "o05-bar.png"), "-crop", f"500x60+0+{gx[1] + gx[5] - 8}", "+repage",
                               "-format", "%#", "info:"], capture_output=True, text=True).stdout
    tools, seen = geometry(await val("GEOM attach Alice")), set()
    for theme in ("Complete", "Humanity", "Adwaita"):  # (changed while the client runs)
        await cl.rexx(f"ICONTHEME {theme}")
        await cl.shot("o05-bar")
        seen.add(bar())
    check(len(seen) == 1 and "" not in seen, f"the tool bar is the same in three icon themes ({len(seen)})")

    # ---- emoji: this system has no colour font (see gtkclient), the package's one is used
    v = await val("EMOJI")
    check(v.split()[1:3] == ["0", "0"] and "Noto Color Emoji" in v, f"all emoji of the picker have a colour picture ({v!r})")
    for what, name in (("attach Alice", "Anhang"), ("del Alice", "Löschen"), ("main.menu", "Menü")):
        if what == "main.menu":
            for n in ("Kaffeeklatsch", "Alice"):
                await cl.rexx(f"CLOSECHAT {n}")
            await asyncio.sleep(0.6)
        gx = geometry(await val(f"GEOM {what}"))
        await xdo("mousemove", gx[0] + gx[4] + gx[6] // 2, gx[1] + gx[5] + gx[7] // 2, "mousedown", 1)
        await asyncio.sleep(1)
        shown = await val("NAMESHOWN")
        await xdo("mouseup", 1)
        await asyncio.sleep(0.6)
        check(shown == name and menus() == 0 and "senden" not in await val("WINDOWS"),
              f"holding the button shows its name and does not press it ({shown!r})")
    check(await when("NAMESHOWN", lambda r: r == "", 5), "and the name goes away again")
    await cl.rexx("OPENCHAT Kaffeeklatsch")
    await cl.rexx("OPENCHAT Alice")
    await when("LASTLINE Alice", lambda r: "nett" in r)
    await asyncio.sleep(1)

    # ---- narrow windows: no menu bar that makes them wide
    for win in ("main", "Alice"):
        n = int(await val(f"GEOM min {win}"))
        check(0 < n <= 300, f"window {win} can be made narrow ({n} pixels)")
    await xdo("key", "ctrl+d")
    check(await when("WGET find", lambda r: r == "1", 5), "a key of an action not in the chat's menus (Ctrl+D, search) works there")
    await xdo("key", "Escape")
    gx = geometry(await val("GEOM main.menu"))
    await cl.rexx("CLOSECHAT Kaffeeklatsch")
    await cl.rexx("CLOSECHAT Alice")
    await asyncio.sleep(0.6)
    await xdo("mousemove", gx[0] + gx[4] + gx[6] // 2, gx[1] + gx[5] + gx[7] // 2, "click", 1)
    check(menus() == 1, f"the menu button in the room list opens the menus ({menus()})")
    await xdo("key", "Escape")
    await cl.rexx("OPENCHAT Kaffeeklatsch")
    await cl.rexx("OPENCHAT Alice")
    await when("LASTLINE Alice", lambda r: "nett" in r)
    await asyncio.sleep(1)

    # ---- sending a file: the chooser fits on the screen; drag and drop
    upload = os.path.join(cl.home, "Einkauf.txt")
    with open(upload, "w") as f:
        f.write("Kuchen\n")
    gx = geometry(await val("GEOM attach Alice"))
    await xdo("mousemove", gx[0] + gx[4] + gx[6] // 2, gx[1] + gx[5] + gx[7] // 2, "click", 1)
    await asyncio.sleep(1.5)
    out = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", "Bild oder Datei senden", "getwindowgeometry"],
                         env=cl.env, capture_output=True, text=True).stdout
    size = [int(v) for v in out.split("Geometry:")[-1].strip().split("x")] if "Geometry:" in out else [9999, 9999]
    check(size[0] <= W and size[1] <= H, f"the file chooser fits on the screen ({size})")
    await cl.shot("o05-chooser")
    await xdo("key", "ctrl+l")
    await xdo("type", upload)
    await asyncio.sleep(0.6)
    await xdo("key", "Return")
    check(await when("LASTLINE Alice", lambda r: "Einkauf.txt" in r, 30), "file chosen and sent")
    drop = os.path.join(cl.home, "Gezogen.txt")
    shutil.copy(upload, drop)
    src = subprocess.Popen([GI_PY, os.path.join(HERE, "fake_files.py"), drop, "300", "700"], env=cl.env)
    await asyncio.sleep(1.5)
    await xdo("mousemove", 350, 740, "mousedown", 1)
    for px, py in ((360, 700), (380, 600), (390, 500), (400, 450), (400, 440)):
        await xdo("mousemove", px, py)
    await xdo("mouseup", 1)
    check(await when("LASTLINE Alice", lambda r: "Gezogen.txt" in r, 30), "a file dropped on the window is sent")
    src.terminate()

    # ---- small screen: windows fill it, input inside
    g = await val("GEOM Alice")
    gx = geometry(g)
    check(gx[2] >= W - 20 and gx[1] + gx[3] >= H - 120, f"chat window fills the small screen ({g})")
    check(gx[5] + gx[7] <= gx[3], f"input inside the window ({g})")
    check(gx[7] >= 36, f"input high enough for a finger ({gx[7]} pixels)")
    await cl.shot("o06-dm")
    await keyboard_part(ctx, cl, val, when)

    # ---- notifications: a tap opens the chat, reading takes them away
    await cl.rexx("CLOSECHAT Alice")
    await cl.rexx("CLOSECHAT Kaffeeklatsch")
    await asyncio.sleep(1)
    n0 = cl.notifications()["n"]
    await p.send(dm, "Klingelt <b>es</b>?")

    async def notified():
        s = cl.notifications()
        return s if s["n"] > n0 and s["open"] else None
    s = await cl.until(notified, 60)
    note = list(s["open"].values())[-1] if s else {}
    check(note.get("title") == "Alice" and note.get("body") == "Klingelt &lt;b&gt;es&lt;/b&gt;?" and "default" in note.get("actions", []),
          f"notification with name and text, markup escaped ({note!r})")
    await asyncio.gather(*(p.c.room_send(dm, "m.room.message", {"msgtype": "m.text", "body": f"Schnell {i}"},
                                         ignore_unverified_devices=True) for i in range(6)))
    await when("ROOMLINE Alice", lambda r: "Schnell" in r)
    await asyncio.sleep(2)
    check(len(cl.notifications()["open"]) == 1, f"six messages at once: one notification ({cl.notifications()['open']})")
    cl.tap_notification()
    check(await when("BUSY Alice", lambda r: True, 20), "a tap on the notification opens the chat")

    async def cleared():
        return not cl.notifications()["open"]
    check(await cl.until(cleared, 20), f"read: the notification is taken away ({cl.notifications()['open']})")

    # ---- iconify: with a tray, all windows go and its icon stays (the AppIcon)
    async def tray():
        return geometry(await val("TRAY"))             # in the tray, iconified, unread badge, x, y

    def windows():                                     # the client's windows, minimized ones not counted
        ids = [i.strip() for i in x11("xprop", "-root", "_NET_CLIENT_LIST").split("#")[-1].split(",") if "0x" in i]
        props = [x11("xprop", "-id", i, "WM_CLASS", "_NET_WM_STATE") for i in ids]
        return [p_ for p_ in props if "amatrix-gtk" in p_ and "_HIDDEN" not in p_]
    check((await tray())[0] == 0, "no tray: no icon")
    await cl.rexx("HIDE")
    await asyncio.sleep(1)
    check(not windows(), "no tray: iconify minimizes all windows")
    await cl.rexx("OPENCHAT Alice")
    await asyncio.sleep(1)
    check(windows(), "and opening a chat brings them back")
    panel = subprocess.Popen(["stalonetray", "--geometry", "3x1+600+0", "--icon-size", "24", "--sticky"], env=cl.env,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    async def embedded(want=1):
        return (await tray())[0] == want
    check(await cl.until(embedded, 20), "a tray appears: the icon goes into it")
    before = len(windows())
    await cl.rexx("MENU - Ikonifizieren")
    await asyncio.sleep(1)
    t = await tray()
    check(before >= 2 and t[1] == 1 and not windows(),
          f"iconified: all {before} windows gone, the icon stays ({t})")
    await p.send(dm, "Bist du da?")

    async def badge():
        return (await tray())[2] == 1
    check(await cl.until(badge, 30), "an unread message: the icon with the badge")
    await cl.shot("o08-tray")
    mouse(t[3], t[4])
    await asyncio.sleep(1.5)
    check((await tray())[1] == 0 and len(windows()) == before, f"a tap on the icon: the windows are back ({len(windows())} of {before})")
    front = subprocess.run(["xdotool", "getactivewindow", "getwindowname"], env=cl.env, capture_output=True, text=True).stdout.strip()
    check(front == "Alice", f"in front the chat with the new message ({front!r})")
    await cl.rexx("OPENCHAT Alice")

    async def no_badge():
        return (await tray())[2] == 0
    check(await cl.until(no_badge, 30), "read: the icon without the badge again")
    # minimized with the title bar's button: out of the task bar, back with the icon
    def bar():                                         # what a task bar lists: {title: window}
        ids = [i.strip() for i in x11("xprop", "-root", "_NET_CLIENT_LIST").split("#")[-1].split(",") if "0x" in i]
        return {x11("xprop", "-id", i, "_NET_WM_NAME").split("=")[-1].strip().strip('"'): i for i in ids
                if "amatrix-gtk" in x11("xprop", "-id", i, "WM_CLASS")}

    def listed():
        return list(bar())

    def minimize(title):
        for n, i in bar().items():
            if n.startswith(title):
                subprocess.run(["xdotool", "windowminimize", i], env=cl.env)
    minimize("Alice")
    await asyncio.sleep(1)
    check("Alice" not in listed() and any(n.startswith("Amatrix") for n in listed()), f"chat minimized: gone from the task bar, the others stay ({listed()})")
    await cl.rexx("OPENCHAT Alice")
    await asyncio.sleep(1)
    check("Alice" in listed(), "opened from the room list: it is back")
    minimize("Alice")
    minimize("Amatrix")
    await asyncio.sleep(1)
    check(not listed(), f"all minimized: nothing left in the task bar ({listed()})")
    t = await tray()
    mouse(t[3], t[4])
    await asyncio.sleep(1.5)
    check("Alice" in listed() and len(listed()) == before, f"a tap on the icon brings them back ({listed()})")
    await cl.rexx("HIDE")
    await asyncio.sleep(1)
    panel.terminate()

    async def not_stranded():
        return subprocess.run(["xdotool", "search", "--name", "^Alice$"], env=cl.env, capture_output=True).stdout and await embedded(0)
    check(await cl.until(not_stranded, 20), "the tray goes away while iconified: the windows are in the task bar again")
    await cl.rexx("OPENCHAT Alice")
    await asyncio.sleep(1)

    # ---- dialogs through their widgets and the menus
    rc, _r = await cl.rexx("MENU - Neuer Raum")
    check(rc == "0" and await val("WGET newroom") == "1", "menu 'Neuer Raum' opens its window")
    await cl.rexx("WSET newroom.name Werkstatt")
    await cl.rexx("WSET newroom.encrypted 0")
    await cl.rexx("WCLICK newroom.go")
    check(await when("BUSY Werkstatt", lambda r: True, 60), "room created, its window opened")
    rc, _r = await cl.rexx("MENU - Nachrichten suchen")
    check(rc == "0" and await val("WGET find") == "1", "menu 'Nachrichten suchen' opens the search")
    for win, title in (("settings", "Einstellungen"), ("profile", "Eigenes Profil"), ("sessions", "Sitzungen"), ("account", "Passwort und Konto"),
                       ("recovery", "Sicherheitsschl"), ("storepass", "Passwort für"), ("join", "Raum betreten")):
        rc, _r = await cl.rexx(f"MENU - {title}")
        vis = await val(f"WGET {win}")
        if vis != "1":
            ctx.diag(f"menu {title}: rc {rc}, window {win} {vis!r}")
        check(vis == "1", f"menu opens the window '{win}'")
        await cl.shot(f"o10-{win}")
        g = geometry(await val(f"GEOM {win}"))
        check(g[2] <= W and g[3] <= H, f"window '{win}' fits on the small screen ({g})")
    await cl.rexx("WSET account.new eins")
    await cl.rexx("WSET account.again zwei")
    await cl.rexx("WCLICK account.change")
    v = await val("WGET account.text")
    check(v and "..." not in v, f"different passwords are refused ({v!r})")
    # settings: a change is saved and there after a restart (checked below)
    await cl.rexx("SETTINGS 3")
    await cl.rexx("WSET settings.24h 0")
    await cl.rexx("WCLICK settings.save")
    v = await val("LASTLINE Alice")
    check(("AM" in v or "PM" in v), f"12-hour clock switched on in the settings ({v!r})")

    # ---- windows come back where they were: a chat after closing, all after a restart (checked below)
    def place(title, x, y, w, h):
        for n, i in bar().items():
            if n.startswith(title):
                subprocess.run(["wmctrl", "-i", "-r", i, "-b", "remove,maximized_vert,maximized_horz"], env=cl.env)
                time.sleep(0.4)
                subprocess.run(["xdotool", "windowsize", "--sync", i, str(w), str(h), "windowmove", "--sync", i, str(x), str(y)],
                               env=cl.env, timeout=10)

    async def where(name):
        return geometry(await val(f"GEOM {name}"))[:4]
    for n in ("find", "settings", "profile", "sessions", "account", "recovery", "storepass", "join"):
        await cl.rexx(f"WCLOSE {n}")
    await cl.rexx("OPENCHAT Alice")
    await cl.rexx("OPENCHAT Kaffeeklatsch")
    await asyncio.sleep(0.6)
    place("Alice", 120, 300, 430, 520)
    await asyncio.sleep(0.5)                           # (closed before it has settled for long)
    g1 = await where("Alice")
    check(g1[2:] == [430, 520] and g1[1] > 200, f"chat window moved and made smaller ({g1})")
    await cl.rexx("CLOSECHAT Alice")
    await cl.rexx("OPENCHAT Alice")
    await asyncio.sleep(1.2)
    g2 = await where("Alice")
    check(g1 == g2, f"closed and opened again: same place and size ({g2})")
    place("Amatrix", 40, 150, 360, 700)
    await asyncio.sleep(1.2)
    gm, gk = await where("main"), await where("Kaffeeklatsch")

    # ---- a second start: no second program, the window comes to the front
    q = subprocess.run([cl.bin], env=dict(cl.env, LANG="de_DE.UTF-8", AMATRIX_TEST=""), timeout=20, capture_output=True)
    check(q.returncode == 0 and cl.running(), "started twice: the second one ends at once, the first runs on")

    # ---- idle: no CPU while nothing happens (no timers, no polling)
    await asyncio.sleep(12)                            # the cursor blinks for 10 s (GTK default)
    t0 = cl.cpu_ticks()
    await asyncio.sleep(20)
    used = cl.cpu_ticks() - t0
    check(used <= 3, f"idle for 20 s: {used * 10} ms CPU")

    # ---- restart: online by itself, everything there, settings kept
    cl.stop()
    cl.start()
    st = await online()
    check(st, f"after a restart online again without the password ({st})")
    v = await when("ROOMS", lambda r: "Kaffeeklatsch" in r and "Alice" in r)
    check(v, f"room list back after the restart ({v!r})")
    check("Anmelden" not in await val("WINDOWS"), "no login window after the restart")
    await cl.rexx("OPENCHAT Alice")
    v = await when("LASTLINE Alice", lambda r: "Bist du da?" in r)
    check(v and ("AM" in v or "PM" in v), f"the changed setting is still there ({v!r})")
    await asyncio.sleep(1)
    v = await where("main")
    check(v == gm, f"after the restart the room list is where it was ({gm} -> {v})")
    v = await where("Alice")
    check(v == g1, f"and so is the chat ({g1} -> {v})")
    await cl.rexx("OPENCHAT Kaffeeklatsch")
    await asyncio.sleep(1)
    v = await where("Kaffeeklatsch")
    check(v == gk, f"a maximized one is maximized again ({gk} -> {v})")

    # ---- log out: back to the login window, nothing of the account left
    await cl.rexx("ANSWER 1")
    await cl.rexx("MENU - Abmelden")
    check(await when("WGET login", lambda r: r == "1", 60), "logged out: the login window is back")
    v = await val("STATUS")
    check("rooms=0" in v, f"no rooms left in the list ({v!r})")
    kept = open(os.path.join(cl.extra, "windows")).read().split()
    check("main" in kept and not any(k.startswith("!") for k in kept), "and none in the file with the windows' places")


async def keyboard_part(ctx, cl, val, when):
    """a keyboard docked at the bottom that shrinks the work area (as onboard
    with "Andocken" + "Arbeitsbereich verkleinern"): inputs stay visible"""
    check = ctx.check
    kb = subprocess.Popen([GI_PY, os.path.join(HERE, "fake_keyboard.py"), "420"], env=cl.env,
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    def workarea():
        out = subprocess.run(["xprop", "-display", DISPLAY, "-root", "_NET_WORKAREA"], capture_output=True, text=True).stdout
        try:
            return [int(x) for x in out.split("=")[1].split(",")[:4]]
        except (IndexError, ValueError):
            return [0, 0, W, H]
    await asyncio.sleep(4)
    area = workarea()
    check(area[3] < H, f"keyboard docked, work area shrunk ({area})")
    edge = area[1] + area[3]
    for name in ("Alice", "Kaffeeklatsch"):
        gx = geometry(await val(f"GEOM {name}"))
        bottom = gx[1] + gx[5] + gx[7]                 # the input's lower edge on screen
        check(bottom <= edge, f"{name}: input above the keyboard (ends at {bottom}, keyboard starts at {edge})")
    check(await val("ATBOTTOM Alice") == "1", "the newest message still in view above the keyboard")
    await cl.shot("o07-keyboard")
    for menu, win, fields in (("Neuer Chat", "newchat", ("newchat.user", "newchat.go")),
                              ("Umfrage", "poll", ("poll.answer6", "poll.send")),
                              ("Passwort und Konto", "account", ("account.again",)),
                              ("Nachrichten suchen", "find", ("find.term",))):
        await cl.rexx(f"MENU {'Alice' if win == 'poll' else '-'} {menu}")
        await asyncio.sleep(1)
        for f in fields:
            g = await val(f"GEOM {f}")
            gx = geometry(g) if len(g.split()) == 8 else [0, 9999, 0, 0, 0, 0, 0, 0]
            check(gx[1] + gx[5] + gx[7] <= edge, f"window {win}: {f} above the keyboard ({g})")
        await cl.shot(f"o07-keyboard-{win}")
        subprocess.run(["xdotool", "key", "Escape"], env=cl.env)
        await asyncio.sleep(0.5)
        check(await val(f"WGET {win}") == "0", f"Escape closes the window {win}")
    kb.terminate()
    await asyncio.sleep(2)
    gx = geometry(await val("GEOM Alice"))
    check(gx[1] + gx[3] >= H - 120, f"keyboard gone: window full height again ({gx})")


async def run_part(part, a, binary, shots, log):
    """one part with its own server, account and program; returns the results"""
    import run_gui
    from peerlib import Context
    run_gui.SHOTS = shots
    run_gui.asyncio = ShortSleeps(2.5 if a.target == "native" else 5)
    home = tempfile.mkdtemp(prefix="amx-gtk-")
    with TestServer() as srv:
        me, other, bob = srv.register("tablet", suffix="\u00e4"), srv.register("peer"), srv.register("bob")
        cl = GtkClient(home, log, srv, binary, shots)
        ctx = Context(srv.http_url, other, me, home, log)
        ctx.bob, ctx.scale = bob, 1
        try:
            if part == "shared":
                cl.start("--server", srv.https_url, "--user", me.localpart, "--password", me.password)
                await asyncio.wait_for(run_gui.scenario(ctx, cl, srv, me), 3000)
            else:
                cl.package()
                cl.start()
                await asyncio.wait_for(own_scenario(ctx, cl, srv, me), 1500)
        except Exception as e:                         # noqa: BLE001 (a test runner)
            import traceback
            ctx.check(False, f"{part}: scenario crashed: {e!r}")
            log("# " + traceback.format_exc().replace("\n", "\n# "))
        finally:
            await ctx.close()
            cl.stop()
            ctx.check(all(c in (0, -signal.SIGTERM) for c in cl.exits), f"{part}: the client never crashed (exit codes {cl.exits})")
            san, crit = cl.problems()
            ctx.check(not san, f"{part}: no sanitizer report ({san[:3]})")
            ctx.check(not crit, f"{part}: no GTK warnings or criticals ({len(crit)}: {crit[:3]})")
            shutil.copy(cl.outfile, os.path.join(shots, f"client-{part}.txt"))
            cl.close()
    if a.keep:
        print("kept", home)
    else:
        shutil.rmtree(home, ignore_errors=True)
    return ctx.results


async def main():
    import logging
    logging.basicConfig(level=logging.ERROR)
    for n in ("nio", "peewee", "asyncio"):
        logging.getLogger(n).setLevel(logging.ERROR)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-v", "--verbose", action="store_true")
    ap.add_argument("--part", choices=["shared", "own"])
    ap.add_argument("--target", default="native", choices=["native", "asan"])
    ap.add_argument("--keep", action="store_true", help="keep the client's home directory")
    a = ap.parse_args()
    out = os.path.join(TOP, "build", a.target)
    r = subprocess.run(["make", "-j2", f"TARGET={a.target}", "gtk"], cwd=TOP, capture_output=True, text=True)
    if r.returncode:
        print(r.stdout[-3000:], r.stderr[-3000:])
        return 2
    shots = os.path.join(out, "gtk-shots")
    shutil.rmtree(shots, ignore_errors=True)
    os.makedirs(shots)
    logpath = os.path.join(out, "gtk-test.log")
    logf = open(logpath, "w", encoding="utf-8")

    def log(line):
        logf.write(line + "\n")
        logf.flush()
        if a.verbose or line.startswith("not ok"):
            print(line, flush=True)

    xvfb = subprocess.Popen(["Xvfb", DISPLAY, "-screen", "0", f"{W}x{H}x24", "-nolisten", "tcp"],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.5)
    wm = subprocess.Popen(["dbus-run-session", "xfwm4", "--compositor=off"], env=dict(os.environ, DISPLAY=DISPLAY),
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.5)
    res, t0 = [], time.time()
    try:
        for part in ([a.part] if a.part else ["shared", "own"]):
            res += await run_part(part, a, os.path.join(out, "gtk", "amatrix-gtk"), shots, log)
    finally:
        wm.terminate()
        xvfb.terminate()
    bad = [n for ok, n in res if not ok]
    print(f"GTK test: {len(res) - len(bad)}/{len(res)} checks ok in {time.time() - t0:.0f}s; log {logpath}, screenshots {shots}")
    return 1 if bad else 0


if __name__ == "__main__":
    try:
        import nio  # noqa: F401
    except ImportError:
        py = ensure_venv()
        os.execv(py, [py] + sys.argv)
    sys.exit(asyncio.run(main()))
