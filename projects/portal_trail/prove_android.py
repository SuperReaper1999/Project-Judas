"""Exercise Rift Patrol on a fresh, read-only copy of an English API 36 emulator.

This runner creates and owns an emulator process. It never targets a physical
phone or installs into a running AVD. Keep the source AVD empty of these apps.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import socket
import subprocess as sp
import time
import xml.etree.ElementTree as ET


APP = "org.projectjudas.riftpatrol"
CONTROL = "org.projectjudas.testtouch23"
ACTIVITY = "/org.projectjudas.runtime.JudasActivity"
COARSE = "android.permission.ACCESS_COARSE_LOCATION"
FINE = "android.permission.ACCESS_FINE_LOCATION"


def check(condition, reason):
    if not condition:
        raise RuntimeError(reason)


def until(callback, detail, timeout=25, interval=.3):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = callback()
        if result:
            return result
        time.sleep(interval)
    raise TimeoutError(detail)


class Device:
    def __init__(self, args):
        self.args = args
        self.out = args.out
        self.sdk = Path(os.environ["ANDROID_HOME"])
        self.adb = self.sdk / "platform-tools/adb"
        self.serial = f"emulator-{args.port}"
        self.owned = False
        self.records = {}
        self.survey = json.loads((args.game / "survey.json").read_text())

    def run(self, *cmd, allow=False, wait=30, binary=False):
        p = sp.run([self.adb, "-s", self.serial, *cmd], capture_output=True, timeout=wait)
        if p.returncode and not allow:
            raise RuntimeError(f"{cmd[:2]}: {p.stderr.decode(errors='replace')} {p.stdout[:250]!r}")
        return p.stdout if binary else p.stdout.decode(errors="replace").strip()

    def shell(self, *cmd, **kw):
        return self.run("shell", *cmd, **kw)

    def record(self, name, data):
        self.records[name] = data
        print("PASS", name, data, flush=True)
        (self.out / "results.json").write_text(json.dumps(self.records, indent=2) + "\n")

    def screenshot(self, name):
        data = self.run("exec-out", "screencap", "-p", binary=True)
        check(data.startswith(b"\x89PNG"), "no screenshot")
        (self.out / (name + ".png")).write_bytes(data)
        return tuple(int.from_bytes(data[i:i+4], "big") for i in (16, 20))

    def focus(self):
        state = self.shell("dumpsys", "window")
        focus = [s.strip() for s in state.splitlines() if "mCurrentFocus=" in s]
        if not focus:
            state = self.shell("dumpsys", "activity", "activities")
            focus = [s.strip() for s in state.splitlines() if "topResumedActivity=" in s]
        return " ".join(focus)

    def boot(self):
        check(self.process.poll() is None, "emulator exited during boot")
        return self.shell("getprop", "sys.boot_completed", allow=True) == "1"

    def start(self):
        self.out.mkdir(parents=True)
        devices = sp.check_output([self.adb, "devices"], text=True)
        for port in range(self.args.port, 5585, 2):
            if f"emulator-{port}" in devices:
                continue
            try:
                with socket.socket() as console, socket.socket() as transport:
                    console.bind(("127.0.0.1", port))
                    transport.bind(("127.0.0.1", port+1))
            except OSError:
                continue
            self.args.port = port
            self.serial = f"emulator-{port}"
            break
        else:
            raise RuntimeError("no free emulator port pair")
        env = dict(os.environ)
        for key in ("XDG_CONFIG_HOME", "XDG_CACHE_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME",
                    "TMPDIR", "LIBGL_ALWAYS_SOFTWARE", "SDL_VIDEODRIVER", "LP_NUM_THREADS"):
            env.pop(key, None)
        with (self.out / "boot.log").open("w") as stream:
            self.process = sp.Popen([self.sdk / "emulator/emulator", "-avd", self.args.avd, "-port",
                                     str(self.args.port), "-read-only", "-no-snapshot", "-no-audio",
                                     "-no-boot-anim", "-no-window", "-gpu", "host", "-feature", "-Vulkan",
                                     "-no-metrics"], stdout=stream, stderr=sp.STDOUT, env=env)
        until(self.boot, "emulator boot", 140, 1)
        check(self.run("emu", "avd", "name").splitlines()[0] == self.args.avd and
              self.shell("getprop", "ro.kernel.qemu") == "1" and
              self.shell("getprop", "ro.build.version.sdk") == "36", "unexpected test device")
        self.owned = True
        self.shell("wm", "size", "720x1440")
        self.shell("wm", "density", "300")
        self.shell("input", "keyevent", "KEYCODE_WAKEUP")
        self.shell("wm", "dismiss-keyguard")
        self.shell("cmd", "location", "set-location-enabled", "true")
        self.record("device", dict(avd=self.args.avd, abi=self.args.abi, api=36,
                                   hostCpu=self.shell("getprop", "ro.product.cpu.abi"), human=False))

    def close(self):
        if hasattr(self, "process") and self.process.poll() is None:
            if self.owned:
                self.run("emu", "kill", allow=True)
            else:
                self.process.terminate()
            try:
                self.process.wait(timeout=45)
            except sp.TimeoutExpired:
                self.process.terminate()
                self.process.wait(timeout=25)

    def install(self, apk, package, abi):
        receipt = json.loads(apk.with_suffix(".build.json").read_text())
        check(receipt["application"]["id"] == package and receipt["developmentSigning"] and
              hashlib.sha256(apk.read_bytes()).hexdigest() == receipt["sha256"], "wrong APK/receipt")
        check(not self.shell("pm", "path", package, allow=True), "test app exists in base AVD")
        check("Success" in self.run("install", "--abi", abi, apk, wait=120), "install failed")
        installed = self.shell("dumpsys", "package", package)
        (self.out / (package + ".txt")).write_text(installed)
        check("primaryCpuAbi=" + abi in installed, "wrong runtime ABI")
        expected = [COARSE, FINE] if package == APP else []
        check(receipt["permissions"] == expected, "incorrect manifest receipt")
        check(all((key in installed) == (key in expected) for key in
                  (COARSE, FINE, "android.permission.ACCESS_BACKGROUND_LOCATION", "android.permission.INTERNET",
                   "android.permission.VIBRATE")), "installed manifest mismatch")
        self.record(package, dict(abi=abi, hash=receipt["sha256"], permissions=expected,
                                  source=receipt["engine"][abi]["source_revision"],
                                  dirty=receipt["engine"][abi]["source_dirty"]))

    def logs(self):
        return self.run("logcat", "-d", "-v", "brief", "Judas.Native:I", "AndroidRuntime:E", "libc:F", "*:S")

    def events(self):
        result = []
        for line in self.logs().splitlines():
            if "JS: PATROL " in line:
                result.append(json.loads(line.split("JS: PATROL ", 1)[1]))
            if any(s in line for s in ("Program link error", "FATAL EXCEPTION", "Fatal signal",
                                       "Renderer initialization failed", "Script fault")):
                raise RuntimeError(line[:300])
        return result

    def event(self, name, timeout=22, **fields):
        def check_event():
            return next((row for row in reversed(self.events()) if row["event"] == name and
                         all(row[key] == value for key, value in fields.items())), None)
        return until(check_event, "no event " + name + " " + str(fields), timeout)

    def pid(self):
        return self.shell("pidof", APP, allow=True)

    def granted(self):
        package = self.shell("dumpsys", "package", APP)
        return tuple(key + ": granted=true" in package for key in (COARSE, FINE))

    def launch(self, tag, sealed, access=None):
        self.run("logcat", "-c")
        check("Status: ok" in self.shell("am", "start", "-W", "-n", APP + ACTIVITY, wait=60), "launch")
        boot = self.event("boot", 65)
        if access is not None:
            check(boot["access"] == access, "wrong launch permission " + str(boot))
        self.event("load-completed" if sealed else "list-completed", sealed=sealed, input="touch")
        time.sleep(.45)
        check(self.screenshot(tag) == (720, 1440), "unexpected portrait surface")
        self.record(tag, dict(boot=boot, sealed=sealed, pid=self.pid()))
        return self.pid()

    def tap(self, x, y):
        self.shell("input", "tap", str(x), str(y))

    def travel(self, which, count):
        self.run("logcat", "-c")
        site = self.survey["sites"][which]
        g = self.survey["extent"]
        x = (site["x"] - g["min"]["x"]) / (g["max"]["x"] - g["min"]["x"])
        y = (site["z"] - g["min"]["z"]) / (g["max"]["z"] - g["min"]["z"])
        self.tap(round(34 + 652*x), round(184 + 776*y))
        return self.event("arrived", ready=site["id"], sealed=count, input="touch")

    def seal(self, which, count, mode, tag):
        self.tap(360, 1148)
        result = self.event("sealed-" + self.survey["sites"][which]["id"], sealed=count, input=mode)
        self.event("save-completed", sealed=count)
        self.record(tag, result)
        time.sleep(.3)
        self.screenshot(tag)

    def slot(self):
        listing = self.shell("run-as", APP, "find", "files", "-name", "patrol.save").splitlines()
        check(len(listing) == 1 and re.fullmatch(r"files/[A-Za-z0-9_./-]+/ProgressSlots/patrol.save", listing[0]),
              "expected one progress slot " + str(listing))
        return self.shell("run-as", APP, "sha256sum", listing[0]).split()[0]

    def dump(self, tag):
        xml = "/data/local/tmp/patrol-ui.xml"
        self.shell("uiautomator", "dump", xml, wait=14)
        content = self.shell("cat", xml)
        (self.out / (tag + ".xml")).write_text(content)
        return list(ET.fromstring(content).iter("node"))

    def choose(self, tag, labels):
        time.sleep(.55)
        nodes = self.dump(tag)
        for label in labels:
            for node in nodes:
                if (label.casefold() == node.get("text", "").casefold() or
                    node.get("resource-id", "").endswith("/" + label)):
                    x1, y1, x2, y2 = map(int, re.findall(r"\d+", node.attrib["bounds"]))
                    self.screenshot(tag)
                    self.tap((x1+x2)//2, (y1+y2)//2)
                    return
        raise RuntimeError("missing " + str(labels) + " on " + tag)

    def consent(self, allow):
        self.tap(189, 1245)
        tag = "allow" if allow else "deny"
        self.choose(tag, ["permission_allow_foreground_only_button", "While using the app"]
                    if allow else ["permission_deny_button", "Don’t allow", "Don't allow"])
        if allow:
            until(lambda: self.granted() == (True, True), "precise grant")
        else:
            self.record("denied", self.event("access", access="denied", input="touch"))

    def fix(self, site, accuracy=None):
        g = self.survey["extent"]
        lon, lat = g["lon"] + site["x"]/g["eastScale"], g["lat"] - site["z"]/g["northScale"]
        if accuracy is not None:
            self.shell("cmd", "location", "providers", "set-test-provider-location", "gps",
                       "--location", f"{lat:.8f},{lon:.8f}", "--accuracy", str(accuracy))
            return
        check("OK" in self.run("emu", "geo", "fix", f"{lon:.8f}", f"{lat:.8f}", "50", "10"), "GPS injection")

    def acquire(self, which, accuracy=None):
        site = self.survey["sites"][which]
        for _ in range(14):
            self.fix(site, accuracy)
            time.sleep(.75)
            events = self.events()
            if events and events[-1]["ready"] == site["id"]:
                return
        raise RuntimeError("no independent, accurate fixes " + str(self.events()[-4:]))

    def downgrade(self):
        self.shell("am", "start", "-W", "-a", "android.settings.APPLICATION_DETAILS_SETTINGS",
                   "-d", "package:" + APP)
        self.choose("settings", ["Permissions"])
        self.choose("permissions", ["Location"])
        self.choose("precision", ["Use precise location"])
        until(lambda: self.granted() == (True, False), "permission downgrade")

    def run_proof(self):
        if self.args.control:
            self.install(self.args.control, CONTROL, "x86_64")
            self.run("logcat", "-c")
            self.shell("am", "start", "-W", "-n", CONTROL + ACTIVITY, wait=65)
            self.event("boot", access="undeclared", input="touch", timeout=65)
            self.event("list-completed", sealed=0)
            time.sleep(.5)
            self.tap(189, 1245)  # Use GPS stays disabled in a location-free package.
            time.sleep(.55)
            check(CONTROL in self.focus(), "touch control lost focus")
            self.travel(0, 0)
            self.seal(0, 1, "touch", "control")
            self.shell("am", "force-stop", CONTROL)
            self.record("touch-control", "no permissions, no dialog")
        self.install(self.args.apk, APP, self.args.abi)
        self.launch("fresh", 0, "notRequested")
        self.travel(0, 0)
        self.seal(0, 1, "touch", "touch-seal")
        check(self.granted() == (False, False), "unexpected permission")
        self.consent(False)
        self.travel(1, 1)
        self.seal(1, 2, "touch", "denied-touch")
        # Only this process's newly installed, disposable test package is cleared.
        self.shell("am", "force-stop", APP)
        check("Success" in self.shell("pm", "clear", APP), "reset isolated profile")
        self.launch("combined", 0, "notRequested")
        self.consent(True)
        self.event("access", input="gps", access="listening")
        self.acquire(0)
        self.record("position", self.event("access", input="gps", access="inside", ready="canopy"))
        self.screenshot("position")
        self.shell("input", "keyevent", "KEYCODE_HOME")
        time.sleep(1)
        # The AVD's simulated GNSS repeats fixes with fresh timestamps. A
        # disposable Android test provider lets us withhold the next sample.
        self.shell("appops", "set", "com.android.shell", "android:mock_location", "allow")
        self.shell("cmd", "location", "providers", "add-test-provider", "gps", "--requiresSatellite")
        self.shell("cmd", "location", "providers", "set-test-provider-enabled", "gps", "true")
        self.shell("am", "start", "-W", "-n", APP + ACTIVITY)
        self.record("foreground-return", self.event("access", input="touch", access="inactive"))
        time.sleep(.35)
        self.tap(189, 1245)
        self.acquire(0, 5)
        self.event("access", access="stale", timeout=18)
        self.tap(360, 1148)
        time.sleep(.5)
        check(not any(r["sealed"] for r in self.events()), "stale location triggered a portal")
        self.screenshot("stale")
        self.record("stale-touch", self.travel(1, 0))
        self.tap(189, 1245)
        self.event("access", input="gps", access="listening")
        self.fix(self.survey["sites"][0], 80)
        self.event("access", access="coarse", ready="")
        self.tap(360, 1148)
        time.sleep(.5)
        check(not any(r["sealed"] for r in self.events()), "poor accuracy triggered a portal")
        self.screenshot("coarse")
        self.record("coarse-touch", self.travel(2, 0))
        self.shell("cmd", "location", "providers", "remove-test-provider", "gps")
        self.run("logcat", "-c")
        time.sleep(.35)
        self.tap(189, 1245)
        self.acquire(0)
        self.seal(0, 1, "gps", "gps-seal")
        self.run("logcat", "-c")
        self.tap(515, 1245)
        self.event("save-completed", sealed=1)
        before, slot = self.pid(), self.slot()
        self.record("committed", dict(pid=before, hash=slot, grants=self.granted()))
        self.downgrade()
        def stopped():
            pid = self.pid()
            check(not pid or pid == before, "unexpected replacement before relaunch")
            return not pid
        until(stopped, "OS did not stop precise process")
        check(self.slot() == slot, "process death changed the saved slot")
        after = self.launch("approximate", 1, "approximate")
        check(before != after and self.slot() == slot, "new process or slot identity")
        self.tap(189, 1245)
        time.sleep(.75)
        check(APP in self.focus() and self.granted() == (True, False), "approximate fallback")
        self.screenshot("approximate-touch")
        self.travel(1, 1)
        self.seal(1, 2, "touch", "continued")
        self.shell("pm", "revoke", APP, COARSE)
        until(lambda: not self.pid(), "OS did not stop revoked process")
        self.launch("revoked", 2, "revoked")
        self.travel(2, 2)
        self.seal(2, 3, "touch", "finished")
        check(self.granted() == (False, False), "revoked grant came back")
        self.record("end", dict(precisePid=before, approximatePid=after, slot=slot, sealed=3))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("game", "apk", "out"):
        parser.add_argument("--" + key, required=True, type=Path)
    parser.add_argument("--control", type=Path)
    parser.add_argument("--avd", required=True)
    parser.add_argument("--abi", choices=["arm64-v8a", "x86_64"], default="x86_64")
    parser.add_argument("--port", type=int, default=5566)
    args = parser.parse_args()
    check(5554 <= args.port <= 5584 and args.port % 2 == 0, "reserved test port range")
    device = Device(args)
    try:
        device.start()
        device.run_proof()
    except Exception:
        if device.owned:
            (device.out / "failure.log").write_text(device.logs())
            device.screenshot("failure")
        raise
    finally:
        device.close()


if __name__ == "__main__":
    main()
