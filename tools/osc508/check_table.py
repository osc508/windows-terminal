#!/usr/bin/env python3
"""Checks what UI Automation says about tables, such as which headers a cell has.

    pip install comtypes
    python check_table.py path/to/WindowsTerminal.exe

It starts Windows Terminal with table.py. It needs a desktop, and takes the keyboard focus.
"""
import ctypes
import pathlib
import subprocess
import sys
import time

sys.coinit_flags = 0
import comtypes  # noqa: E402
import comtypes.client  # noqa: E402

comtypes.client.GetModule("UIAutomationCore.dll")
from comtypes.gen import UIAutomationClient as U  # noqa: E402

uia = comtypes.client.CreateObject(U.CUIAutomation8, interface=U.IUIAutomation5)
here = pathlib.Path(__file__).resolve().parent
failures = 0


def check(what, got, wanted):
    global failures
    failures += got != wanted
    print(f"ok    {what}" if got == wanted else f"FAIL  {what}: {got!r}, not {wanted!r}", flush=True)


def until(get, seconds=10):
    end = time.monotonic() + seconds
    while True:
        try:
            result = get()
        except comtypes.COMError:
            result = None
        if result or time.monotonic() > end:
            return result
        time.sleep(0.1)


def find(prop, value, root):
    return root.FindFirst(U.TreeScope_Descendants, uia.CreatePropertyCondition(prop, value)) or None


def node(id):
    return find(U.UIA_AutomationIdPropertyId, f"osc508-{id}", window)


def pattern(id, name):
    found = node(id).GetCurrentPattern(getattr(U, f"UIA_{name}PatternId"))
    return found.QueryInterface(getattr(U, f"IUIAutomation{name}Pattern")) if found else None


def names(elements):
    return [elements.GetElement(i).CurrentName for i in range(elements.Length)] if elements else []


def headers(id):
    item = pattern(id, "TableItem")
    return (names(item.GetCurrentColumnHeaderItems()), names(item.GetCurrentRowHeaderItems())) if item else None


def place(id):
    item = pattern(id, "GridItem")
    return (item.CurrentRow, item.CurrentColumn, item.CurrentRowSpan, item.CurrentColumnSpan,
            item.CurrentContainingGrid.CurrentName) if item else None


def area(id):
    r = node(id).CurrentBoundingRectangle
    return (r.left, r.top, r.right, r.bottom)


def press(vk):
    ctypes.windll.user32.keybd_event(vk, 0, 0, 0)
    ctypes.windll.user32.keybd_event(vk, 0, 2, 0)


proc = subprocess.Popen([sys.argv[1], sys.executable, str(here / "console.py"), str(here / "table.py")])
try:
    ours = uia.CreateAndCondition(uia.CreatePropertyCondition(U.UIA_ProcessIdPropertyId, proc.pid),
                                  uia.CreatePropertyCondition(U.UIA_ClassNamePropertyId, "CASCADIA_HOSTING_WINDOW_CLASS"))
    window = until(lambda: uia.GetRootElement().FindFirst(U.TreeScope_Children, ours) or None, 60)
    if not window:
        raise SystemExit("Windows Terminal didn't open")
    press(0xFF)  # Windows only lets a program that had the last input change the foreground window
    ctypes.windll.user32.SetForegroundWindow(window.CurrentNativeWindowHandle)
    terminal = until(lambda: find(U.UIA_ClassNamePropertyId, "TermControl", window), 30)
    terminal.SetFocus()
    if not until(lambda: node(61), 20):
        raise SystemExit("the program's tree didn't arrive")

    grid, table = pattern(2, "Grid"), pattern(2, "Table")
    check("the grid has a size", (grid.CurrentRowCount, grid.CurrentColumnCount), (3, 3))
    check("a cell can be found by its place", grid.GetItem(1, 2).CurrentName, "Oslo")
    # XAML loses a table's list of column headers on the way to other programs, for every table in every app
    # (CUIATableProviderWrapper::GetColumnHeaders, fixed in microsoft/microsoft-ui-xaml#11820 for WinUI only).
    # Screen readers ask the cell instead, which is checked below.
    try:
        columns = names(table.GetCurrentColumnHeaders())
    except comtypes.COMError:
        columns = []
    check("the grid has its column headers, or XAML lost them", columns in ([], ["Name", "Email", "City"]), True)
    print(f"      it has {columns}")
    check("and row headers", names(table.GetCurrentRowHeaders()), ["Ada Berg", "Kim Lee"])
    check("a cell has a place", place(23), (1, 2, 1, 1, "Customers"))
    check("and both headers", headers(23), (["City"], ["Ada Berg"]))
    check("a row header has a column header", headers(31), (["Name"], []))
    check("a column header has none", headers(13), ([], []))
    check("the focus is in a cell", until(lambda: uia.GetFocusedElement().CurrentName == "Oslo"), True)
    press(0x28)  # Down
    check("and moves", until(lambda: uia.GetFocusedElement().CurrentName == "Seoul"), True)
    check("to one with another row header", headers(33), (["City"], ["Kim Lee"]))

    grid = pattern(3, "Grid")
    check("a table without sizes has one", (grid.CurrentRowCount, grid.CurrentColumnCount), (2, 2))
    check("and no Table pattern without headers", pattern(3, "Table"), None)
    check("its cells are counted", place(52), (1, 1, 1, 1, "Sizes"))
    check("and have no headers", headers(52), ([], []))

    row = node(60)
    check("a row with a name keeps it", (row.CurrentName, row.CurrentHelpText), ("postgres", "PID 917"))
    check("and isn't a cell", (place(60), headers(60)), (None, None))
    left, top, right, bottom = area(60)
    check("a cell without bounds is where its row is", area(62), (left, top, right, bottom))
    check("a cell with bounds isn't", (area(61)[:2], area(61)[2] < right, area(61)[3]), ((left, top), True, bottom))
    whole = terminal.CurrentBoundingRectangle
    check("and the row isn't everywhere", right - left < whole.right - whole.left and bottom - top < whole.bottom - whole.top, True)
    # This looks in the control view, which is the one that screen readers use.
    check("a row without a name is left out", node(20), None)
    check("but its cells aren't", node(23).CurrentName, "Oslo")
finally:
    proc.kill()
print(f"{failures} failed")
sys.exit(1 if failures else 0)
