#!/usr/bin/env python3
"""GUI test of the GTK client (gui-gtk/), invisible under Xvfb.

    tests/gtk/run_gtk.py [-v] [--keyboard]

Builds build/native/gtk/amatrix-gtk, starts a private Synapse
(tests/server), an Xvfb display of the tablet's size (800x1280) with the Xfce
window manager, and the client with its test socket (AMATRIX_TEST).  A peer
(matrix-nio) chats with it; the checks talk to the client through the test
socket the way the Amiga GUI test uses the ARexx port.  --keyboard docks the
on-screen keyboard (onboard) and checks that the input stays above it.

TAP lines in build/native/gtk-test.log, screenshots in build/native/gtk-shots/.
"""
import argparse, asyncio, os, shutil, signal, subprocess, sys, tempfile, time

HERE = os.path.dirname(os.path.abspath(__file__))
TOP = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, os.path.join(TOP, "tests"))
sys.path.insert(0, os.path.join(TOP, "tests", "server"))
from server import TestServer, ensure_venv  # noqa: E402

DISPLAY = ":77"
W, H = 800, 1280
SHOTS = os.path.join(TOP, "build", "native", "gtk-shots")
BIN = os.path.join(TOP, "build", "native", "gtk", "amatrix-gtk")


class Client:
    """amatrix-gtk with its test socket"""

    def __init__(self, home, log, srv):
        self.home, self.log, self.srv = home, log, srv
        self.sock = os.path.join(home, "ctl.sock")
        self.proc = None

    def start(self):
        env = dict(os.environ, DISPLAY=DISPLAY, HOME=self.home, LANG="de_DE.UTF-8",
                   XDG_CONFIG_HOME=os.path.join(self.home, ".config"),
                   XDG_DATA_HOME=os.path.join(self.home, ".local", "share"),
                   SSL_CERT_FILE=self.srv.ca_pem, AMATRIX_TEST=self.sock, GTK_THEME="Adwaita",
                   NO_AT_BRIDGE="1", ASAN_OPTIONS="detect_leaks=0")
        if os.path.exists(self.sock):
            os.remove(self.sock)
        self.out = open(os.path.join(self.home, "client-out.txt"), "a")
        self.proc = subprocess.Popen([BIN], env=env, stdout=self.out, stderr=subprocess.STDOUT)
        end = time.time() + 20
        while time.time() < end and not os.path.exists(self.sock):
            time.sleep(0.1)

    async def cmd(self, line):
        r, w = await asyncio.open_unix_connection(self.sock)
        w.write((line + "\n").encode())
        await w.drain()
        ans = (await asyncio.wait_for(r.readline(), 30)).decode().rstrip("\n")
        w.close()
        rc, _, res = ans.partition(" ")
        res = res.replace("\\n", "\n").replace("\\\\", "\\")
        self.log(f"# {line[:70]!r} -> {rc} {res[:200]!r}")
        return int(rc), res

    async def until(self, fn, secs):
        end = time.time() + secs
        while time.time() < end:
            v = await fn()
            if v:
                return v
            await asyncio.sleep(0.5)
        return None

    def cpu_ticks(self):
        with open(f"/proc/{self.proc.pid}/stat") as f:
            st = f.read().rsplit(")", 1)[1].split()
        return int(st[11]) + int(st[12])          # utime + stime

    def stop(self):
        if self.proc and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(10)
            except subprocess.TimeoutExpired:
                self.proc.kill()


def shot(name):
    subprocess.run(["import", "-display", DISPLAY, "-window", "root", os.path.join(SHOTS, name + ".png")],
                   capture_output=True)


async def scenario(ctx, cl, srv, me, keyboard):
    from nio import RoomCreateResponse
    check = ctx.check

    async def status():
        return (await cl.cmd("STATUS"))[1]

    # the login window
    await asyncio.sleep(2)
    rc, wins = await cl.cmd("WINDOWS")
    check("Anmelden" in wins, f"login window open ({wins!r})")
    shot("00-login")
    rc, _ = await cl.cmd(f"LOGIN {srv.https_url} {me.localpart} wrong-password")
    lt = await cl.until(lambda: _login_failed(cl), 60)
    check(lt, f"wrong password: the login window says so ({lt!r})")
    rc, _ = await cl.cmd(f"LOGIN {srv.https_url} {me.localpart} {me.password}")
    st = await cl.until(lambda: _online(cl), 120)
    check(st, f"online ({st})")
    rc, wins = await cl.cmd("WINDOWS")
    check("Anmelden" not in wins, "login window closed after the login")
    shot("01-online")

    p = await ctx.peer()
    await p.c.set_displayname("Alice")
    dm = await p.c.room_create(is_direct=True, invite=[me.user_id],
                               initial_state=[{"type": "m.room.encryption", "state_key": "",
                                               "content": {"algorithm": "m.megolm.v1.aes-sha2"}}])
    check(isinstance(dm, RoomCreateResponse), "peer: direct chat created")
    dm = dm.room_id
    room = await p.create_room(invite=[me.user_id], encrypted=True, name="Kaffeeklatsch")

    async def invites():
        return "invites=2" in await status()
    check(await cl.until(invites, 120), "two invitations in the list")
    rc, v = await cl.cmd("ROOMLINE Kaffeeklatsch")
    check(v == "Einladung von Alice", f"second line of an invitation names the inviter ({v!r})")
    rc, v = await cl.cmd("ROOMS")
    shot("02-invitations")

    rc1, _ = await cl.cmd("ACCEPT Alice")
    rc2, _ = await cl.cmd("ACCEPT Kaffeeklatsch")
    check(rc1 == 0 and rc2 == 0, f"accepted both (rc {rc1}, {rc2})")
    ok = await p.wait(lambda: p.joined(dm, me.user_id) and p.joined(room, me.user_id), 120)
    check(ok, "peer sees the client in both rooms")
    # an accepted invitation opens its chat (as on the Amiga): close them again
    await asyncio.sleep(3)
    await cl.cmd("CLOSE Alice")
    await cl.cmd("CLOSE Kaffeeklatsch")
    await p.refresh_devices(me.user_id)

    # history for "older": 45 messages before the chat is opened
    for i in range(1, 46):
        await p.c.room_send(room, "m.room.message", {"msgtype": "m.text", "body": f"Nachricht {i}"},
                            ignore_unverified_devices=True)
    await p.send(room, "Wer hat <Kuchen> & Kaffee mitgebracht? https://example.org/kuchen")

    async def roomline():
        rc, v = await cl.cmd("ROOMLINE Kaffeeklatsch")
        return v if "Kuchen" in v else None
    v = await cl.until(roomline, 120)
    check(v and v.startswith("Alice: Wer hat <Kuchen>"), f"room list shows the newest message ({v!r})")
    rc, n = await cl.cmd("UNREAD Kaffeeklatsch")
    check(int(n or 0) >= 1, f"unread count in the room list ({n})")
    shot("03-roomlist")

    # open the chat: the newest page, the 'new messages' mark, at the bottom
    rc, _ = await cl.cmd("OPENCHAT Kaffeeklatsch")
    check(rc == 0, "chat window opened")

    async def loaded():
        rc, b = await cl.cmd("BUSY Kaffeeklatsch")
        return b if rc == 0 and b.startswith("0|") else None
    check(await cl.until(loaded, 120), "history loaded")
    await asyncio.sleep(1)
    rc, t = await cl.cmd("TEXTS 200 Kaffeeklatsch")
    lines = t.split("\n")
    check(any("neue Nachrichten" in l for l in lines), "'neue Nachrichten' mark shown")
    check(any(l.startswith("- ") and l.endswith(" -") for l in lines), "day separator shown")
    last = lines[-1]
    check("Alice: Wer hat <Kuchen> & Kaffee mitgebracht? https://example.org/kuchen" in last,
          f"last line: special characters and link intact ({last!r})")
    check(not any("Nachricht 1" == l.split(": ", 1)[-1] for l in lines), "only the newest page loaded")
    # more unread (46) than loaded: the mark on top, the view there, a note
    rc, b = await cl.cmd("BUSY Kaffeeklatsch")
    check("Weitere ungelesene" in b, f"note: more unread messages than loaded ({b!r})")
    rc, b = await cl.cmd("SCROLLPOS Kaffeeklatsch")
    v, up, pg = (float(x) for x in b.split())
    check(v < 60, f"view at the 'neue Nachrichten' mark at the top ({b})")

    async def read():
        rc, n = await cl.cmd("UNREAD Kaffeeklatsch")
        return n == "0"
    check(await cl.until(read, 60), "room marked as read (unread 0)")
    shot("04-chat")

    # writing: through the input and the send button, Markdown as HTML
    rc, _ = await cl.cmd("SAY Kaffeeklatsch|Ich! Mit **Sahne** und _Liebe_ 🍰")
    check(rc == 0, "typed and sent")
    ok = await p.wait_message(room, me.user_id, "Ich! Mit **Sahne** und _Liebe_ 🍰", 60)
    check(ok, "peer got our message")
    ev = next((e for e in reversed(p.events) if e.sender == me.user_id), None)
    check(ev is not None and "<strong>Sahne</strong>" in (ev.formatted_body or ""),
          f"sent with HTML formatting ({getattr(ev, 'formatted_body', None)!r})")

    async def own_line():
        rc, t = await cl.cmd("LASTLINE Kaffeeklatsch")
        return t if "Sahne" in t else None
    t = await cl.until(own_line, 60)
    check(t and t.endswith("Ich! Mit Sahne und Liebe 🍰"), f"own message shown, formatted ({t!r})")
    rc, t = await cl.cmd("INPUT Kaffeeklatsch")
    check(t == "", "input empty after sending")

    # a message from the peer arrives live and the view follows it
    await p.send(room, "Lecker!")

    async def live():
        rc, t = await cl.cmd("LASTLINE Kaffeeklatsch")
        return t if t.endswith("Alice: Lecker!") else None
    check(await cl.until(live, 60), "live message shown")
    await asyncio.sleep(0.5)
    rc, b = await cl.cmd("ATBOTTOM Kaffeeklatsch")
    check(b == "1", "view follows the new message")

    # older messages, up to the start of the chat; scrolled to the top first,
    # as a user would: what was on screen stays there
    await cl.cmd("SCROLLTOP Kaffeeklatsch")
    await asyncio.sleep(0.3)
    for _ in range(4):
        rc, _ = await cl.cmd("OLDER Kaffeeklatsch")
        if rc:
            break
        await cl.until(loaded, 60)
    rc, t = await cl.cmd("TEXTS 200 Kaffeeklatsch")
    lines = t.split("\n")
    check(any(l.endswith("Alice: Nachricht 1") for l in lines), "older pages loaded down to message 1")
    nums = [int(l.rsplit(" ", 1)[1]) for l in lines if "Alice: Nachricht " in l]
    check(nums == sorted(nums) and len(nums) == 45, f"messages in order, none twice ({len(nums)})")
    rc, b = await cl.cmd("BUSY Kaffeeklatsch")
    check(b.split("|")[1] == "1", f"start of the chat reached ({b})")
    rc, b = await cl.cmd("SCROLLPOS Kaffeeklatsch")
    v, up, pg = (float(x) for x in b.split())
    check(v > 0 and v + pg < up - 8, f"older messages came in above, the view stayed on what it showed ({b})")
    await cl.cmd("SCROLLTOP Kaffeeklatsch")
    await asyncio.sleep(0.5)
    shot("05-chat-top")

    # the direct chat in a second window
    await p.send(dm, "Hallo! Schön, dass du da bist.")
    rc, _ = await cl.cmd("OPENCHAT Alice")
    check(rc == 0, "second chat window opened")

    async def dm_line():
        rc, t = await cl.cmd("LASTLINE Alice")
        return t if "Schön" in t else None
    check(await cl.until(dm_line, 60), "direct chat shows the message")
    rc, wins = await cl.cmd("WINDOWS")
    check("Kaffeeklatsch" in wins and "Alice" in wins, f"two chat windows ({wins!r})")
    async def maximized():
        rc, g = await cl.cmd("GEOM Alice")
        gx = [int(x) for x in g.split()]
        return g if gx[2] >= W - 20 else None
    await cl.until(maximized, 10)
    rc, g = await cl.cmd("GEOM Alice")
    gx = [int(x) for x in g.split()]
    check(gx[2] >= W - 20 and gx[1] + gx[3] >= H - 120, f"chat window fills the small screen ({g})")
    check(gx[5] + gx[7] <= gx[3], f"input inside the window ({g})")
    shot("06-dm")

    if keyboard:
        await keyboard_part(ctx, cl)

    # idle: no CPU while nothing happens (no timers, no polling)
    await asyncio.sleep(12)                    # cursor blink stops after 10 s (GTK default)
    t0 = cl.cpu_ticks()
    await asyncio.sleep(20)
    used = cl.cpu_ticks() - t0
    check(used <= 3, f"idle for 20 s: {used * 10} ms CPU")

    # restart: logs in again by itself with the saved session
    cl.stop()
    cl.start()
    st = await cl.until(lambda: _online(cl), 120)
    check(st, f"after a restart online again without the password ({st})")
    async def rooms_back():
        rc, v = await cl.cmd("ROOMS")
        return v if "Kaffeeklatsch" in v and "Alice" in v else None
    v = await cl.until(rooms_back, 60)
    check(v, f"room list back after the restart ({v!r})")
    rc, wins = await cl.cmd("WINDOWS")
    check("Anmelden" not in wins, "no login window after the restart")
    await p.close()


async def keyboard_part(ctx, cl):
    """a keyboard docked at the bottom that shrinks the work area (as onboard
    with "Andocken" + "Arbeitsbereich verkleinern"): the input stays visible"""
    check = ctx.check
    env = dict(os.environ, DISPLAY=DISPLAY)
    kb = subprocess.Popen(["python3.12", os.path.join(HERE, "fake_keyboard.py"), "420"], env=env,
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    await asyncio.sleep(4)
    out = subprocess.run(["xprop", "-display", DISPLAY, "-root", "_NET_WORKAREA"], capture_output=True, text=True).stdout
    try:
        area = [int(x) for x in out.split("=")[1].split(",")[:4]]
    except Exception:
        area = [0, 0, W, H]
    check(area[3] < H, f"keyboard docked, work area shrunk ({area})")
    for name in ("Alice", "Kaffeeklatsch"):
        rc, g = await cl.cmd(f"GEOM {name}")
        gx = [int(x) for x in g.split()]
        bottom = gx[1] + gx[5] + gx[7]           # the input's bottom edge on screen (client area)
        check(bottom <= area[1] + area[3], f"{name}: input above the keyboard (input ends at {bottom}, "
                                           f"keyboard starts at {area[1] + area[3]})")
    rc, b = await cl.cmd("ATBOTTOM Alice")
    check(b == "1", "the newest message still in view above the keyboard")
    shot("07-keyboard")
    kb.terminate()
    await asyncio.sleep(2)
    rc, g = await cl.cmd("GEOM Alice")
    gx = [int(x) for x in g.split()]
    check(gx[1] + gx[3] >= H - 120, f"keyboard gone: window full height again ({g})")


async def _online(cl):
    rc, s = await cl.cmd("STATUS")
    return s if s.startswith("Online") else None


async def _login_failed(cl):
    rc, s = await cl.cmd("LOGINTEXT")
    vis, _, text = s.partition("|")
    return text if vis == "1" and text else None


async def main():
    import logging
    logging.basicConfig(level=logging.ERROR)
    for n in ("nio", "peewee", "asyncio"):
        logging.getLogger(n).setLevel(logging.ERROR)
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("-v", "--verbose", action="store_true")
    ap.add_argument("--keyboard", action="store_true", help="also test with a docked on-screen keyboard")
    ap.add_argument("--target", default="native", choices=["native", "asan"])
    a = ap.parse_args()
    global BIN
    BIN = os.path.join(TOP, "build", a.target, "gtk", "amatrix-gtk")
    r = subprocess.run(["make", "-j2", f"TARGET={a.target}", "gtk"], cwd=TOP, capture_output=True, text=True)
    if r.returncode:
        print(r.stdout[-3000:], r.stderr[-3000:])
        return 2
    os.makedirs(SHOTS, exist_ok=True)
    for f in os.listdir(SHOTS):
        os.remove(os.path.join(SHOTS, f))
    logpath = os.path.join(TOP, "build", "native", "gtk-test.log")
    logf = open(logpath, "w", encoding="utf-8")

    def log(line):
        logf.write(line + "\n")
        logf.flush()
        if a.verbose or line.startswith("not ok"):
            print(line, flush=True)

    xvfb = subprocess.Popen(["Xvfb", DISPLAY, "-screen", "0", f"{W}x{H}x24", "-nolisten", "tcp"],
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.5)
    wm = subprocess.Popen(["xfwm4", "--compositor=off"], env=dict(os.environ, DISPLAY=DISPLAY),
                          stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.5)
    home = tempfile.mkdtemp(prefix="amx-gtk-")
    from peerlib import Context
    try:
        with TestServer() as srv:
            me, other = srv.register("tablet"), srv.register("peer")
            cl = Client(home, log, srv)
            cl.start()
            ctx = Context(srv.http_url, other, me, home, log)
            try:
                await asyncio.wait_for(scenario(ctx, cl, srv, me, a.keyboard), 900)
            except Exception as e:
                import traceback
                ctx.check(False, f"scenario crashed: {e!r}")
                log("# " + traceback.format_exc().replace("\n", "\n# "))
            finally:
                await ctx.close()
                if cl.proc and cl.proc.poll() not in (None, 0, -signal.SIGTERM):
                    ctx.check(False, f"client exited with {cl.proc.returncode}")
                cl.stop()
                out = open(os.path.join(home, "client-out.txt"), errors="replace").read()
                san = [l for l in out.splitlines() if ("AddressSanitizer" in l or "runtime error" in l) and "third_party/libolm" not in l]
                ctx.check(not san, f"no sanitizer report ({san[:3]})")
                crit = [l for l in out.splitlines() if "CRITICAL" in l]
                ctx.check(not crit, f"no GTK criticals ({crit[:3]})")
    finally:
        wm.terminate()
        xvfb.terminate()
    res = ctx.results
    bad = [n for ok, n in res if not ok]
    print(f"{len(res) - len(bad)}/{len(res)} checks passed; log {logpath}, screenshots {SHOTS}")
    for n in bad:
        print(f"  FAIL: {n}")
    shutil.rmtree(home, ignore_errors=True)
    return 0 if not bad else 1


if __name__ == "__main__":
    try:
        import nio  # noqa: F401
    except ImportError:
        py = ensure_venv()
        os.execv(py, [py] + sys.argv)
    sys.exit(asyncio.run(main()))
