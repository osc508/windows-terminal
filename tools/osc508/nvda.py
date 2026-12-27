#!/usr/bin/env python3
"""Writes down what NVDA says in Windows Terminal while a program runs.

    python nvda.py path/to/nvda.exe path/to/WindowsTerminal.exe path/to/program.py output-folder

The program is demo/list.py in https://github.com/osc508/poc, or described.py here. This starts both,
presses keys, and prints NVDA's speech after each one, from NVDA's own log. No sound is
made. It needs a desktop, and takes the keyboard focus. Close any NVDA that's running first.
"""
import ctypes
import pathlib
import re
import subprocess
import sys
import time
from ctypes import wintypes

user32 = ctypes.windll.user32
nvda, terminal, demo = (str(pathlib.Path(a).resolve()) for a in sys.argv[1:4])
out = pathlib.Path(sys.argv[4]).resolve()
config = out / "config"
config.mkdir(parents=True, exist_ok=True)
log = out / "nvda.log"
transcript = open(out / "transcript.txt", "w", encoding="utf-8")
(config / "nvda.ini").write_text("""[general]
showWelcomeDialogAtStartup = False
[update]
autoCheck = False
askedAllowUsageStats = True
[speech]
synth = silence
""")


STEPS = {
    "list.py": [("Down", 0x28), ("Down", 0x28), ("Up", 0x26), ("Enter", 0x0D), ("t, which filters the list", ord("T")),
                ("Backspace, which clears the filter", 0x08), ("q, which quits the demo", ord("Q"))],
    "starts.py": [("1, which asks, draws, and describes later", ord("1")), ("2, which draws and describes at once", ord("2")),
                  ("3, which asks and never describes", ord("3")), ("4, which only draws", ord("4")),
                  ("1 again", ord("1")), ("3 again", ord("3")), ("q, which quits the demo", ord("Q"))],
    "described.py": [("Enter, which opens the dialog", 0x0D), ("c, which changes its message", ord("C")),
                     ("Tab", 0x09), ("Escape, which closes it", 0x1B), ("Tab, to the field with a hint", 0x09),
                     ("c, which changes the hint", ord("C")), ("d, which describes them with a string", ord("D")),
                     ("Tab, to the button", 0x09), ("Enter, which opens the dialog", 0x0D),
                     ("c, which changes its message", ord("C")), ("Tab", 0x09), ("Escape, which closes it", 0x1B),
                     ("Tab, to the field with a hint", 0x09), ("c, which changes the hint", ord("C")),
                     ("q, which quits the demo", ord("Q"))],
}


def say(line):
    print(line, flush=True)
    transcript.write(line + "\n")


def read_log():
    return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""


def press(vk):
    # Without KEYEVENTF_EXTENDEDKEY the arrows are the ones on the number pad, which NVDA has its own uses for.
    extended = 1 if 0x25 <= vk <= 0x28 else 0
    user32.keybd_event(vk, 0, extended, 0)
    user32.keybd_event(vk, 0, extended | 2, 0)


def window_of(pid):
    found = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def each(hwnd, _):
        owner, name = wintypes.DWORD(), ctypes.create_unicode_buffer(256)
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        user32.GetClassNameW(hwnd, name, 256)
        if owner.value == pid and name.value == "CASCADIA_HOSTING_WINDOW_CLASS" and user32.IsWindowVisible(hwnd):
            found.append(hwnd)
        return True

    user32.EnumWindows(each, 0)
    return found and found[0]


def until(get, seconds, what):
    end = time.monotonic() + seconds
    while not (result := get()):
        if time.monotonic() > end:
            print(read_log()[-5000:])
            raise SystemExit(f"gave up waiting for {what}")
        time.sleep(0.2)
    return result


def step(what, do, seconds=3):
    """Does something, and prints what NVDA says in the next few seconds."""
    start = len(read_log())
    do()
    time.sleep(seconds)
    say(f"\n{what}")
    spoken = re.findall(r"^Speaking \[(.*)\]\r?$", read_log()[start:], re.M)
    for line in spoken:
        # Only the strings, not the commands between them
        words = re.sub(r"\w+Command ?\([^()]*\)", "", line)
        said = [a or b for a, b in re.findall(r"'((?:[^'\\]|\\.)*)'|\"((?:[^\"\\]|\\.)*)\"", words)]
        say("    " + "  ".join(said))
    if not spoken:
        say("    (nothing)")


reader = subprocess.Popen([nvda, "--minimal", "--log-level=12", f"--log-file={log}", f"--config-path={config}"])
app = None
try:
    until(lambda: "NVDA initialized" in read_log(), 90, "NVDA")
    here = pathlib.Path(__file__).resolve().parent

    def start():
        global app
        app = subprocess.Popen([terminal, sys.executable, str(here / "console.py"), demo, str(out / "demo.log")])
        hwnd = until(lambda: window_of(app.pid), 60, "Windows Terminal")
        press(0xFF)  # Windows only lets a program that had the last input change the foreground window
        user32.SetForegroundWindow(hwnd)

    step("The demo starts", start, 8)
    for what, vk in STEPS.get(pathlib.Path(demo).name, STEPS["list.py"]):
        step(what, lambda: press(vk))
finally:
    if app:
        app.kill()
    subprocess.run([nvda, "--quit"], timeout=30, check=False)
    if reader.poll() is None:
        reader.kill()
