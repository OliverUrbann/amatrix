#!/usr/bin/env python3
"""Network stress test for the emulated AmigaOS 4, without Amatrix:

    tests/emu/netstress.py [SECONDS]      (default 900)

Boots the OS 4 test image (remote.Os4Vm), checks it (ping, crash log), then
four shell loops in the guest fetch a 1 MB file and small files from an
HTTP server here with the system's wget.  Reports every 30 s whether the
emulator still runs.  21.11.2026: QEMU-UAE died after < 30 s with a segfault
in slirp_insque (the same as in the GUI test): the crash is in the emulator's
SLIRP, not in Amatrix.
"""
import asyncio, sys, os, time, threading, subprocess
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from remote import Remote, Os4Vm
BIG = os.urandom(1 << 20); SMALL = os.urandom(2000)
hits = {"big": 0, "small": 0}
class H(BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def do_GET(self):
        body = BIG if "big" in self.path else SMALL
        hits["big" if "big" in self.path else "small"] += 1
        self.send_response(200); self.send_header("Content-Length", str(len(body))); self.end_headers()
        try: self.wfile.write(body)
        except Exception: pass
srv = ThreadingHTTPServer(("127.0.0.1", 0), H); port = srv.server_address[1]
threading.Thread(target=srv.serve_forever, daemon=True).start()
DUR = int(sys.argv[1]) if len(sys.argv) > 1 else 900
async def main():
    r = Remote(); vm = Os4Vm(r.port); vm.start()
    print("ready", await r.wait_ready(600), flush=True)
    ok, rep = await r.health(vm, 60); print("health", ok, flush=True)
    if not ok: print(rep); vm.stop(); return
    for n in range(4):
        script = (f"Lab loop\nwget -q -O RAM:dl{n} http://10.0.2.2:{port}/big\n" +
                  "".join(f"wget -q -O RAM:sm{n} http://10.0.2.2:{port}/small{k}\n" for k in range(10)) +
                  "Skip loop BACK\n")
        r.put(f"RAM:loop{n}", script.encode())
    while r.jobs: await asyncio.sleep(0.5)          # the loop files first (SH jumps the queue)
    print("one wget:", (await r.sh(f"wget -O RAM:t1 http://10.0.2.2:{port}/small0\nList RAM:t1", timeout=60))[-300:], hits, flush=True)
    print((await r.sh("List RAM:loop#?"))[-300:], flush=True)
    for n in range(4):
        await r.sh(f"Run >NIL: <NIL: Execute RAM:loop{n}")
    t0 = time.time(); last = dict(hits)
    while time.time() - t0 < DUR:
        await asyncio.sleep(30)
        alive = all(p.poll() is None for p in vm.procs)
        print(f"{int(time.time()-t0):4d}s alive={alive} big={hits['big']} small={hits['small']} "
              f"(+{hits['big']-last['big']}/+{hits['small']-last['small']})", flush=True)
        last = dict(hits)
        if not alive: break
    seg = subprocess.run("dmesg | grep segfault | tail -1", shell=True, capture_output=True, text=True).stdout
    print("last segfault:", seg.strip())
    print("result: emulator", "ALIVE" if all(p.poll() is None for p in vm.procs) else "DIED")
    vm.stop()
asyncio.run(main())
