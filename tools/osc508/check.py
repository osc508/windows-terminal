#!/usr/bin/env python3
"""Checks OSC 508 in Windows Terminal through UI Automation, the way a screen reader reads it.

    pip install comtypes pillow
    python check.py path/to/WindowsTerminal.exe path/to/poc/demo/list.py output-folder

It starts Windows Terminal with the demo program, prints the tree, presses keys, uses the nodes'
patterns, and says what's wrong. It needs a desktop, and takes the keyboard focus. The output folder
gets the trees, the events and a screenshot.
"""
import ctypes
import pathlib
import subprocess
import sys
import time

sys.coinit_flags = 0  # events arrive on other threads, without a message loop here
import comtypes  # noqa: E402
import comtypes.client  # noqa: E402

comtypes.client.GetModule("UIAutomationCore.dll")
from comtypes.gen import UIAutomationClient as U  # noqa: E402

ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))  # bounds in real pixels
exe, demo, out = sys.argv[1], sys.argv[2], pathlib.Path(sys.argv[3])
out.mkdir(parents=True, exist_ok=True)
log = (out / "demo.log").resolve()
log.write_text("")
uia = comtypes.client.CreateObject(U.CUIAutomation8, interface=U.IUIAutomation5)
TYPES = {v: k[4:-13] for k, v in vars(U).items() if k.startswith("UIA_") and k.endswith("ControlTypeId")}
failures = 0
events = []


def check(ok, what):
    global failures
    failures += not ok
    print(("ok    " if ok else "FAIL  ") + what, flush=True)
    return ok


def until(get, seconds=10):
    """The first true result, or the last one."""
    end = time.monotonic() + seconds
    while True:
        try:
            result = get()
        except comtypes.COMError:
            result = None  # it went away while we looked
        if result or time.monotonic() > end:
            return result
        time.sleep(0.1)


def find(prop, value, root=None):
    found = (root or uia.GetRootElement()).FindFirst(U.TreeScope_Descendants, uia.CreatePropertyCondition(prop, value))
    return found or None


def node(id):
    return find(U.UIA_AutomationIdPropertyId, f"osc508-{id}", window)


def pattern(element, name):
    found = element.GetCurrentPattern(getattr(U, f"UIA_{name}PatternId"))
    return found.QueryInterface(getattr(U, f"IUIAutomation{name}Pattern")) if found else None


def rect(element):
    r = element.CurrentBoundingRectangle
    return r.left, r.top, r.right, r.bottom


def describe(element):
    pos, size = (element.GetCurrentPropertyValue(p) for p in (U.UIA_PositionInSetPropertyId, U.UIA_SizeOfSetPropertyId))
    parts = [TYPES.get(element.CurrentControlType, "?"), repr(element.CurrentName or "")]
    if pos > 0:
        parts.append(f"{pos} of {size}")
    if value := pattern(element, "Value"):
        parts.append(f"value={value.CurrentValue!r}")
    if (item := pattern(element, "SelectionItem")) and item.CurrentIsSelected:
        parts.append("selected")
    if element.CurrentHasKeyboardFocus:
        parts.append("focused")
    return " ".join(parts)


def tree(element, depth=0):
    lines = ["  " * depth + describe(element)]
    child = uia.ControlViewWalker.GetFirstChildElement(element)
    while child:
        lines += tree(child, depth + 1)
        child = uia.ControlViewWalker.GetNextSiblingElement(child)
    return lines


def focused():
    return uia.GetFocusedElement().CurrentName


def press(vk):
    ctypes.windll.user32.keybd_event(vk, 0, 0, 0)
    ctypes.windll.user32.keybd_event(vk, 0, 2, 0)


class Events(comtypes.COMObject):
    _com_interfaces_ = [U.IUIAutomationFocusChangedEventHandler, U.IUIAutomationNotificationEventHandler]

    def HandleFocusChangedEvent(self, sender):
        events.append(f"focus {sender.CurrentName}")

    def HandleNotificationEvent(self, sender, kind, processing, text, activity):
        events.append(f"notification {text}")


def heard(text, seconds=5):
    return until(lambda: text in events, seconds)


here = pathlib.Path(__file__).resolve().parent
proc = subprocess.Popen([exe, sys.executable, str(here / "console.py"), str(pathlib.Path(demo).resolve()), str(log)])
try:
    # There may be other Windows Terminal windows, such as the one a CI runner runs in.
    ours = uia.CreateAndCondition(uia.CreatePropertyCondition(U.UIA_ProcessIdPropertyId, proc.pid),
                                  uia.CreatePropertyCondition(U.UIA_ClassNamePropertyId, "CASCADIA_HOSTING_WINDOW_CLASS"))
    window = until(lambda: uia.GetRootElement().FindFirst(U.TreeScope_Children, ours) or None, 60)
    if not check(bool(window), "Windows Terminal opens"):
        raise SystemExit(1)
    hwnd = window.CurrentNativeWindowHandle
    press(0xFF)  # Windows only lets a program that had the last input change the foreground window
    ctypes.windll.user32.SetForegroundWindow(hwnd)
    check(until(lambda: ctypes.windll.user32.GetForegroundWindow() == hwnd), "it's in the foreground")
    terminal = until(lambda: find(U.UIA_ClassNamePropertyId, "TermControl", window), 30)
    check(bool(terminal), "its terminal is there")
    terminal.SetFocus()
    handler = Events()
    uia.AddFocusChangedEventHandler(None, handler)
    uia.AddNotificationEventHandler(window, U.TreeScope_Subtree, None, handler)

    if not check(bool(until(lambda: node(14), 20)), "the program's tree arrives"):
        print("\n".join(tree(window)))
        print("The program's log:", log.read_text())
        raise SystemExit(1)
    lines = tree(terminal)
    print("\n".join(lines))
    (out / "tree-start.txt").write_text("\n".join(lines), encoding="utf-8")
    text = "\n".join(lines)
    check("List 'Fruit'" in text, "the list box is a list")
    check("ListItem 'alpha' 1 of 5" in text, "its options are list items with positions")
    check("Edit 'Filter'" in text, "the search box is an edit field")
    check(until(lambda: focused() == "alpha"), "the selected option has the focus")
    check(not pattern(terminal, "Text"), "the screen's own text is out of the way")

    t, a, b = rect(terminal), rect(node(10)), rect(node(11))
    print("terminal", t, "alpha", a, "beta", b)
    check(t[0] <= a[0] < a[2] <= t[2] and t[1] <= a[1] < a[3] <= t[3], "alpha is inside the terminal")
    check(a[2] - a[0] > a[3] - a[1] > 5 and b[1] == a[3], "beta is the row below alpha")
    try:
        from PIL import ImageDraw, ImageGrab
        shot = ImageGrab.grab(all_screens=True)
        ImageDraw.Draw(shot).rectangle(a, outline="red", width=2)
        shot.save(out / "alpha.png")
    except Exception as e:  # only for people to look at
        print("no screenshot:", e)

    press(0x28)  # Down
    check(until(lambda: focused() == "beta"), "Down moves the focus to beta")
    check(heard("focus beta"), "and there's a focus event for it")
    press(0x0D)  # Enter
    check(heard("notification Picked beta"), "the program's announcement arrives")

    invoke = pattern(node(12), "Invoke")
    if check(bool(invoke), "gamma can be invoked"):
        invoke.Invoke()
        check(until(lambda: "recv [4, 0, 12, 1]" in log.read_text()), "invoking it clicks it in the program")
        check(until(lambda: focused() == "gamma"), "and the focus follows")
    node(13).SetFocus()
    check(until(lambda: "recv [4, 0, 13, 2]" in log.read_text()), "focusing delta focuses it in the program")

    pattern(node(2), "Value").SetValue("ta")
    check(until(lambda: not node(10)), "setting the filter's value takes alpha away")
    check(bool(node(11)) and bool(node(13)), "and keeps beta and delta")
    (out / "tree-filtered.txt").write_text("\n".join(tree(terminal)), encoding="utf-8")

    # It can arrive after everything above, and would look like a second one below.
    check(heard("notification Picked gamma"), "the announcement for gamma arrives too")
    seen = len(events)
    press(ord("Q"))
    check(until(lambda: not node(1)), "the tree goes when the program ends")
    check(until(lambda: pattern(terminal, "Text")), "and the screen's own text is back")
    check(not any("Picked" in e for e in events[seen:]), "nothing is announced twice")
finally:
    (out / "events.txt").write_text("\n".join(events), encoding="utf-8")
    print("events:", *events, sep="\n  ")
    uia.RemoveAllEventHandlers()
    proc.kill()
print(f"{failures} failed")
sys.exit(1 if failures else 0)
