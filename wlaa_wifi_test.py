"""Host test of wlaa_wifi: a stand-in for wpa_supplicant 0.6.4's control socket."""
import os, shutil, signal, socket, subprocess, sys, tempfile, threading, time
here = os.path.dirname(os.path.abspath(__file__)); T = tempfile.mkdtemp(prefix="wfi", dir="/tmp")
exe = T + "/w"
subprocess.check_call(["cc", "-Wall", "-Wextra", "-Werror", "-fsanitize=address", "-DWLAA_DIR=\"%s\"" % T, "-DCTRL_DIR=\"%s\"" % T,
                       "-DHOLD_S=2", "-DFIRST_S=-1", "-o", exe, here + "/wlaa_wifi.c"])
subprocess.check_call(["cc", "-Wall", "-Wextra", "-Werror", "-DWLAA_DIR=\"%s\"" % T, "-DCTRL_DIR=\"%s\"" % T, "-DHOLD_S=1", "-DFIRST_S=4", "-o", exe + "1", here + "/wlaa_wifi.c"])
class Client:
    def __init__(s): s.state = "SCANNING"; s.cmds = []; s.deaf = False; s.s = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM); s.s.bind(T + "/mlan0"); threading.Thread(target=s.run, daemon=True).start()
    def event(s, a):
        try: s.s.sendto(b"<2>CTRL-EVENT-SCAN-RESULTS ", a)
        except OSError: pass
    def run(s):
        while True:
            try: m, a = s.s.recvfrom(100)
            except OSError: continue
            m = m.decode()
            if s.deaf: continue
            if m != "STATUS": s.cmds.append(m)
            if m == "STATUS": s.event(a); r = "ssid=SecretNet\nwpa_state=%s\n" % s.state
            elif m == "DISCONNECT": s.state = "DISCONNECTED"; r = "OK\n"
            elif m == "RECONNECT": s.state = "SCANNING"; r = "OK\n"
            else: r = "UNKNOWN COMMAND\n"
            try: s.s.sendto(r.encode(), a)
            except OSError: pass          # it was stopped before our answer
c = Client(); beat = threading.Event()
def phone():
    while True:
        if beat.is_set(): open(T + "/wlaa.phone", "w").write("%d\n" % time.clock_gettime(time.CLOCK_MONOTONIC))
        time.sleep(.3)
threading.Thread(target=phone, daemon=True).start()
def until(f, s=7):
    e = time.time() + s
    while time.time() < e:
        if f(): return True
        time.sleep(.05)
    return False
def mode(m): open(T + "/wlaa.wifi_mode", "w").write(m + "\n")
def start(): return subprocess.Popen([exe, "mlan0"])
n = 0
def ok(v, w):
    global n; n += 1
    if not v: print("FAIL:", w, c.state, c.cmds); print(open(T + "/wlaa_wifi.log").read(), flush=True); subprocess.call(["pkill", "-9", "-f", "^" + T + "/w"]); os._exit(1)
p = start(); time.sleep(1.5); ok(not c.cmds, "no phone: nothing sent")
beat.set(); ok(until(lambda: c.state == "DISCONNECTED"), "phone: search stopped"); time.sleep(1.2); ok(c.cmds == ["DISCONNECT"], "stopped once")
beat.clear(); time.sleep(.4); open(T + "/wlaa.phone", "w").close(); time.sleep(1.2); ok(c.cmds == ["DISCONNECT"], "marker empty for a moment: the phone is still here"); beat.set(); time.sleep(.4)
c.state = "ASSOCIATING"; ok(until(lambda: c.state == "DISCONNECTED", 2), "switched on during a session: stopped again")
beat.clear(); ok(until(lambda: c.state == "SCANNING"), "phone gone: on again"); ok(not os.path.exists(T + "/wlaa.wifi_paused"), "note gone")
c.cmds.clear(); c.state = "DISCONNECTED"; beat.set(); time.sleep(1.5); beat.clear(); time.sleep(4); ok(not c.cmds and c.state == "DISCONNECTED", "switched off by the owner: left alone")
c.state = "COMPLETED"; beat.set(); time.sleep(1.5); ok(not c.cmds, "already connected: left alone")
c.state = "SCANNING"; ok(until(lambda: c.state == "DISCONNECTED"), "connection lost on the way: search stopped")
open(T + "/wlaa.off", "w"); ok(until(lambda: c.state == "SCANNING"), "wireless stopped: on again"); os.unlink(T + "/wlaa.off")
ok(until(lambda: c.state == "DISCONNECTED"), "wireless started: stopped"); p.send_signal(signal.SIGTERM); ok(p.wait(5) == 0 and c.state == "SCANNING", "ended: on again")
p = start(); ok(until(lambda: c.state == "DISCONNECTED"), "third run"); p.kill(); p.wait(); beat.clear(); time.sleep(2.5)
p = start(); ok(until(lambda: c.state == "SCANNING"), "killed: the next run puts it back"); p.terminate(); p.wait()
c.state = "SCANNING"; p = start(); open(T + "/wlaa.off", "w").close(); f = open(T + "/wcp.active", "w"); f.write("%d\n" % time.clock_gettime(time.CLOCK_MONOTONIC)); f.close()
ok(until(lambda: c.state == "DISCONNECTED"), "an iPhone is a phone too"); os.unlink(T + "/wcp.active"); ok(until(lambda: c.state == "SCANNING"), "the iPhone has left"); os.unlink(T + "/wlaa.off"); p.terminate(); p.wait()
c.state = "COMPLETED"; mode("off"); p = start(); ok(until(lambda: c.state == "DISCONNECTED"), "off: also a connected client")
mode("normal"); ok(until(lambda: c.state == "SCANNING"), "normal: on again"); c.cmds.clear(); beat.set(); time.sleep(1.5); ok(not c.cmds, "normal: a phone changes nothing")
mode("paused"); ok(until(lambda: c.state == "DISCONNECTED"), "paused, chosen during a session"); mode("end"); ok(p.wait(5) == 0 and c.state == "SCANNING", "end: on again, and it ends"); mode("paused"); beat.clear()
# the car starts: the phone goes first
def first(): os.path.exists(T + "/wlaa.phone") and os.unlink(T + "/wlaa.phone"); c.cmds.clear(); return subprocess.Popen([exe + "1", "mlan0"])
time.sleep(.5); c.state = "SCANNING"; p = first(); ok(until(lambda: c.state == "DISCONNECTED", 2), "start: quiet before a phone comes")
time.sleep(1); ok(c.cmds == ["DISCONNECT"], "start: stays quiet"); ok(until(lambda: c.state == "SCANNING", 5), "start: nobody came, on again"); time.sleep(1.5); ok(c.cmds == ["DISCONNECT", "RECONNECT"], "start: only once"); p.terminate(); p.wait()
c.state = "SCANNING"; p = first(); until(lambda: c.state == "DISCONNECTED", 2); beat.set(); time.sleep(5); ok(c.cmds == ["DISCONNECT"], "start: a phone came, no gap"); beat.clear(); ok(until(lambda: c.state == "SCANNING"), "then as before"); p.terminate(); p.wait()
c.state = "COMPLETED"; p = first(); time.sleep(1.5); ok(not c.cmds, "start: already connected, left alone"); p.terminate(); p.wait()
mode("normal"); c.state = "SCANNING"; p = first(); time.sleep(1.5); ok(not c.cmds, "start, normal: nothing"); p.terminate(); p.wait(); mode("paused")
c.deaf = True; beat.set(); p = start(); time.sleep(3); ok(p.poll() is None, "no answer: keeps running"); p.terminate(); ok(p.wait(8) == 0, "no answer: still ends")
ok("SecretNet" not in open(T + "/wlaa_wifi.log").read() and not os.path.exists(T + "/wlaa_wifi.sock"), "no network name in the log")
shutil.rmtree(T); print("wlaa_wifi test: %d ok" % n)
