#!/usr/bin/env python3
"""Runs the debug APK in the Android emulator that is connected, with positions made up here.

  python3 tests/android/check_app.py APK LAT LON EXPECTED... [--shots DIR]

Every EXPECTED text has to be on the screen, and tools/jlog/listen.py on this PC
has to get the place, also while the screen is off.
"""
import argparse
import os
import pathlib
import re
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[2]
APP = "jp.nao700.imadoko"
CODE = "0123456789ABCDE4"
SETTINGS = f"""<?xml version='1.0' encoding='utf-8' standalone='yes' ?>
<map><boolean name="jlog" value="true" /><string name="lan_code">{CODE}</string><string name="lan_address">10.0.2.2</string></map>
"""


def fail(message: str) -> SystemExit:
    if "GITHUB_ACTIONS" in os.environ:  # the page of the run shows these
        print("::error::" + message[-3000:].replace("%", "%25").replace("\n", "%0A"), flush=True)
    return SystemExit("FAILED: " + message)


def adb(*args: str, data: str | None = None) -> str:
    r = subprocess.run(["adb", *args], input=data, capture_output=True, text=True, encoding="utf-8", timeout=240)
    if r.returncode:
        raise fail(f"adb {' '.join(args)}: {r.stdout}{r.stderr}")
    return r.stdout


def screen() -> str:
    # Fails while the screen is still moving.
    for _ in range(5):
        r = subprocess.run(["adb", "exec-out", "uiautomator dump /dev/tty"], capture_output=True, text=True, encoding="utf-8")
        if "<hierarchy" in r.stdout:
            return r.stdout
        time.sleep(1)
    raise fail("no dump of the screen: " + r.stdout + r.stderr)


def wait(what: str, f, seconds: int):
    end = time.time() + seconds
    while time.time() < end:
        if result := f():
            print("ok:", what, flush=True)
            return result
        time.sleep(1)
    raise fail(what)


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("apk")
    p.add_argument("lat")
    p.add_argument("lon")
    p.add_argument("expected", nargs="+")
    p.add_argument("--shots", type=pathlib.Path, default=pathlib.Path("shots"))
    args = p.parse_args()
    args.shots.mkdir(exist_ok=True)

    def shot(name: str) -> None:
        with open(args.shots / f"{name}.png", "wb") as f:
            subprocess.run(["adb", "exec-out", "screencap", "-p"], stdout=f, check=True)

    def move() -> None:
        adb("emu", "geo", "fix", args.lon, args.lat, "120", "9")

    adb("install", "-r", "-g", args.apk)
    adb("shell", "am", "force-stop", APP)
    adb("shell", f"run-as {APP} sh -c 'mkdir -p shared_prefs; cat > shared_prefs/settings.xml'", data=SETTINGS)
    adb("shell", "input", "keyevent", "KEYCODE_WAKEUP")
    adb("shell", "wm", "dismiss-keyguard")
    adb("logcat", "-c")
    log = args.shots / "jlog.txt"
    with open(log, "w", encoding="utf-8") as out:
        jlog = subprocess.Popen([sys.executable, "tools/jlog/listen.py", "--lan", CODE], cwd=ROOT, stdout=out)
    try:
        adb("shell", "am", "start", "-W", "-n", f"{APP}/.MainActivity")

        def on_screen() -> bool:
            move()
            dump = screen()
            return all(text in dump for text in args.expected)

        try:
            wait("on the screen: " + ", ".join(args.expected), on_screen, 90)
        except SystemExit:
            fail("on the screen: " + " | ".join(t for t in re.findall(r'text="([^"]*)"', screen()) if t)
                 + "\n" + adb("logcat", "-d", "-b", "crash"))
            raise
        finally:
            shot("light")

        def messages(state: str) -> list[str]:
            return [line for line in log.read_text(encoding="utf-8").splitlines() if f"'APP_IMADOKO_STATE': '{state}'" in line]

        wait("JLOG gets the place", lambda: move() or messages("LIVE"), 40)
        wait("the screen tells it", lambda: "の JLOG へ送信中" in screen(), 20)
        adb("shell", "input", "keyevent", "KEYCODE_SLEEP")
        time.sleep(3)
        before = len(messages("LIVE"))
        wait("JLOG still gets it with the screen off", lambda: move() or len(messages("LIVE")) >= before + 3, 60)
        adb("shell", "input", "keyevent", "KEYCODE_WAKEUP")
        adb("shell", "wm", "dismiss-keyguard")
        adb("shell", "cmd", "uimode", "night", "yes")
        time.sleep(4)
        move()
        time.sleep(2)
        shot("dark")
        size = [int(v) for v in re.findall(r"\d+", adb("shell", "wm", "size").splitlines()[-1])]
        adb("shell", "input", "swipe", *map(str, (size[0] // 2, size[1] * 3 // 4, size[0] // 2, size[1] // 4, 400)))
        time.sleep(2)
        shot("list")
        switch = re.search(r'resource-id="[^"]*:id/jlog"[^>]*bounds="\[(\d+),(\d+)\]\[(\d+),(\d+)\]"', screen())
        if not switch:
            raise fail("the switch for JLOG is not on the screen")
        x1, y1, x2, y2 = map(int, switch.groups())
        adb("shell", "input", "tap", str((x1 + x2) // 2), str((y1 + y2) // 2))
        wait("JLOG is told the end", lambda: messages("OFF"), 15)
        wait("the service has ended", lambda: "SendService" not in adb("shell", "dumpsys", "activity", "services", APP), 15)
        crashes = adb("logcat", "-d", "-b", "crash")
        if APP in crashes:
            raise fail(crashes)
    finally:
        adb("shell", "cmd", "uimode", "night", "no")
        jlog.terminate()
        notice = "::notice::" if "GITHUB_ACTIONS" in os.environ else ""
        print(notice + "JLOG: " + log.read_text(encoding="utf-8").splitlines()[-1])


if __name__ == "__main__":
    main()
