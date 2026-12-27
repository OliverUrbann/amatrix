"""amatrix-gtk behind the same interface as the emulated Amiga in
tests/gui/run_gui.py, so that its scenario tests the GTK client too: the test
socket takes the commands of the ARexx port; "Extra:" is the client's data
directory; Herald's part is played by fake_desktop.py."""
import asyncio
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
DISPLAY = ":77"
LANGS = {"deutsch": "de_DE.UTF-8", "english": "en_US.UTF-8"}
GI_PY = os.environ.get("AMX_GI_PYTHON") or shutil.which("python3.12") or "/usr/bin/python3"   # one with PyGObject


class GtkClient:
    gtk = True

    def __init__(self, home, log, srv, binary, shots):
        self.home, self.log, self.srv, self.bin, self.shots = home, log, srv, binary, shots
        self.sock = os.path.join(home, "ctl.sock")
        self.extra = os.path.join(home, "xdg", "amatrix")           # data and settings
        self.state = os.path.join(home, "notify.json")
        self.opened = os.path.join(home, "opened.txt")              # what "browser" and "viewer" were given
        self.outfile = os.path.join(home, "client-out.txt")
        self.lang = "deutsch"
        self.proc = self.desk = None
        self.exits = []
        os.makedirs(self.extra, exist_ok=True)
        apps = os.path.join(home, "apps", "applications")
        os.makedirs(apps, exist_ok=True)
        for n, cmd, mime in (("browser", f"sh -c 'echo \"$0\" >>{self.opened}' %u", "x-scheme-handler/http;x-scheme-handler/https;"),
                             ("viewer", f"{GI_PY} {os.path.join(HERE, 'fake_viewer.py')} {self.opened} %f", "text/plain;image/png;")):
            with open(os.path.join(apps, n + ".desktop"), "w") as f:
                f.write(f"[Desktop Entry]\nType=Application\nName={n}\nExec={cmd}\nMimeType={mime}\n")
        with open(os.path.join(home, "xdg", "mimeapps.list"), "w") as f:
            f.write("[Default Applications]\nx-scheme-handler/http=browser.desktop\nx-scheme-handler/https=browser.desktop\n"
                    "text/plain=viewer.desktop\nimage/png=viewer.desktop\n")
        icons = os.path.join(home, "apps", "icons", "Complete", "48")     # an icon theme with all of the tool bar's names
        os.makedirs(icons, exist_ok=True)
        for n in ("go-up", "mail-reply-sender", "document-edit", "edit-delete", "face-smile", "mail-attachment",
                  "contact-new", "dialog-information", "system-log-out"):
            with open(os.path.join(icons, n + ".svg"), "w") as f:
                f.write('<svg xmlns="http://www.w3.org/2000/svg" width="48" height="48"><rect x="6" y="6" width="36" height="36" fill="#a040c0"/></svg>')
        with open(os.path.join(home, "apps", "icons", "Complete", "index.theme"), "w") as f:
            f.write("[Icon Theme]\nName=Complete\nInherits=hicolor\nDirectories=48\n\n[48]\nSize=48\nType=Scalable\n")
        run = os.path.join(home, "run")
        os.makedirs(run, mode=0o700, exist_ok=True)
        self.bus = subprocess.Popen(["dbus-daemon", "--session", "--nofork", "--print-address"], stdout=subprocess.PIPE, text=True)
        self.env = dict(os.environ, DISPLAY=DISPLAY, HOME=home, XDG_CONFIG_HOME=os.path.join(home, "xdg"),
                        XDG_DATA_HOME=os.path.join(home, "xdg"), XDG_RUNTIME_DIR=run,
                        XDG_DATA_DIRS=os.path.join(home, "apps") + ":/usr/local/share:/usr/share",
                        DBUS_SESSION_BUS_ADDRESS=self.bus.stdout.readline().strip(),
                        SSL_CERT_FILE=srv.ca_pem, AMATRIX_TEST=self.sock, GTK_THEME="Adwaita", NO_AT_BRIDGE="1",
                        ASAN_OPTIONS="detect_leaks=0", TZ="Europe/Berlin", G_MESSAGES_DEBUG="")
        self.env.pop("LC_ALL", None)
        self.desk = subprocess.Popen([GI_PY, os.path.join(HERE, "fake_desktop.py"), self.state], env=self.env)

    # ---- the program

    def package(self):
        """like the unpacked archive on a system without an emoji font"""
        d = os.path.join(self.home, "pkg")
        os.makedirs(d)
        self.bin = shutil.copy(self.bin, d)
        font = subprocess.run(["fc-match", "-f", "%{file}", "Noto Color Emoji"], capture_output=True, text=True).stdout
        shutil.copy(font, os.path.join(d, "NotoColorEmoji.ttf"))
        conf = os.path.join(self.home, "fonts.conf")
        with open(conf, "w") as f:
            f.write('<?xml version="1.0"?><!DOCTYPE fontconfig SYSTEM "fonts.dtd"><fontconfig>'
                    '<include>/etc/fonts/fonts.conf</include><selectfont><rejectfont>'
                    '<glob>/usr/share/fonts/*Emoji*</glob></rejectfont></selectfont></fontconfig>')
        self.env["FONTCONFIG_FILE"] = conf

    def start(self, *args):
        if os.path.exists(self.sock):
            os.remove(self.sock)
        with open(self.outfile, "a") as out:
            self.proc = subprocess.Popen([self.bin, *args], env=dict(self.env, LANG=LANGS[self.lang]), stdout=out,
                                         stderr=subprocess.STDOUT)
        end = time.time() + 30
        while time.time() < end and not os.path.exists(self.sock) and self.proc.poll() is None:
            time.sleep(0.1)

    def running(self):
        if not self.proc:
            return False
        if self.proc.poll() is not None:
            self.exits.append(self.proc.returncode)
            self.proc = None
        return self.proc is not None

    def stop(self):
        if self.running():
            self.proc.terminate()
            try:
                self.proc.wait(20)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
            self.running()

    def close(self):
        self.stop()
        for p in (self.desk, self.bus):
            p.terminate()

    def cpu_ticks(self):
        with open(f"/proc/{self.proc.pid}/stat") as f:
            st = f.read().rsplit(")", 1)[1].split()
        return int(st[11]) + int(st[12])                             # utime + stime

    # ---- the interface of run_gui.Amiga

    async def one(self, line, secs=60):
        if not self.running():
            return None, ""
        try:
            r, w = await asyncio.open_unix_connection(self.sock, limit=1 << 24)
            w.write((line + "\n").encode())
            await w.drain()
            ans = (await asyncio.wait_for(r.readline(), secs)).decode("utf-8", "replace").rstrip("\n")
            w.close()
        except (OSError, asyncio.TimeoutError) as e:
            self.log(f"# {line[:80]!r}: {e!r}")
            return None, ""
        rc, _, res = ans.partition(" ")
        res = re.sub(r"\\(.)", lambda m: "\n" if m.group(1) == "n" else m.group(1), res).strip(" ")
        self.log(f"# {line[:80]!r} -> {rc} {res[:1500]!r}")
        return rc, res

    async def rexx(self, *cmds, secs=60):
        rc, res = None, ""
        for c in cmds:
            rc, res = await self.one(c.replace("Extra:", self.extra + "/"), secs)
            if c == "WINDOWS":                                       # and those of other programs
                out = subprocess.run(["xdotool", "search", "--onlyvisible", "--name", ".", "getwindowname", "%@"], env=self.env,
                                     capture_output=True, text=True).stdout
                res += "|" + "|".join(out.splitlines())
        return rc, res

    def notifications(self):
        try:
            return json.load(open(self.state))
        except (OSError, ValueError):
            return {"n": 0, "open": {}, "apps": []}

    async def rexx_raw(self, lines, secs=60):
        text = "\n".join(lines)
        res = os.path.join(self.extra, "res.txt")
        if "Status >Extra:status-now.txt" in text:
            with open(os.path.join(self.extra, "status-now.txt"), "w") as f:
                f.write("Amatrix\n" if self.running() else "nothing\n")
        elif "Extra:Amatrix " in text:
            self.lang = re.search(r"LANGUAGE=(\w+)", text).group(1)
            self.start()
        elif "address HERALD" in text:
            s = self.notifications()
            r = "1" if "VERSION" in text else str(s["n"]) if "UNREAD" in text else " ".join(s["apps"])
            with open(res, "w") as f:
                f.write(f"R={r}\n")
        return True

    async def shot(self, name):
        await asyncio.sleep(0.4)
        subprocess.run(["import", "-display", DISPLAY, "-window", "root", os.path.join(self.shots, name + ".png")],
                       capture_output=True)

    async def settle(self, secs=300):
        pass

    async def pull(self):
        pass

    async def debug_log(self):
        return open(self.outfile, errors="replace").read() if os.path.exists(self.outfile) else ""

    async def until(self, cond, secs):
        end = time.time() + secs
        while time.time() < end:
            v = await cond()
            if v:
                return v
            await asyncio.sleep(0.4)
        return await cond()

    def tap_notification(self):
        self.desk.send_signal(signal.SIGUSR1)

    def problems(self):
        """sanitizer reports and GTK criticals in the client's output"""
        out = open(self.outfile, errors="replace").read().splitlines() if os.path.exists(self.outfile) else []
        san = [l for l in out if ("AddressSanitizer" in l or "runtime error" in l) and "third_party/libolm" not in l]
        return san, [l for l in out if ("CRITICAL" in l or "WARNING" in l) and "Locale not supported" not in l
                     # GTK's own, once, when the tray takes the icon
                     and "gdk_window_thaw_toplevel_updates" not in l]


class ShortSleeps:
    """asyncio for run_gui.py: its waits are made for a 68k, a PC needs a fraction"""

    def __init__(self, cap):
        self.cap = cap

    def __getattr__(self, name):
        return getattr(asyncio, name)

    async def sleep(self, secs):
        await asyncio.sleep(min(secs, self.cap))
