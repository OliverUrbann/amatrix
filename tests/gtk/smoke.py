"""Start test of amatrix-gtk (needs a display and AMATRIX_TEST): the program
starts, its login window opens, the test socket answers.

    python3 smoke.py path/to/amatrix-gtk
"""
import os, socket, subprocess, sys, time

sock = os.environ["AMATRIX_TEST"]
p = subprocess.Popen([sys.argv[1]])
for _ in range(100):
    if os.path.exists(sock):
        break
    time.sleep(0.2)
time.sleep(1)
ok = False
try:
    s = socket.socket(socket.AF_UNIX)
    s.connect(sock)
    s.sendall(b"WINDOWS\n")
    ans = s.recv(4096).decode()
    print("WINDOWS ->", ans.strip())
    ok = ans.startswith("0 ") and "Anmelden" in ans
    if "--emoji" in sys.argv:                          # number, without picture, not in colour, font
        s.sendall(b"EMOJI\n")
        ans = s.recv(4096).decode().split(" ", 4)
        print("EMOJI ->", ans)
        ok = ok and ans[2:4] == ["0", "0"]
    s.sendall(b"QUIT\n")
except OSError as e:
    print("no answer:", e)
try:
    p.wait(10)
except subprocess.TimeoutExpired:
    p.kill()
print("start test", "ok" if ok else "FAILED")
sys.exit(0 if ok else 1)
