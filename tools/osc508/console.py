#!/usr/bin/env python3
"""Runs the shared demo program (demo/list.py in https://github.com/osc508/poc) on Windows.

    python console.py path/to/list.py [log file]

The demo is written for Unix, so this gives it stand-ins for termios, tty and select, and puts the
console in the mode where the terminal's messages arrive as escape sequences. With a log file, it also
stays for a few seconds after the demo ends, so a test can see what the terminal does then.
"""
import ctypes
import os
import queue
import runpy
import sys
import threading
import time
import types
from ctypes import wintypes

k = ctypes.WinDLL("kernel32", use_last_error=True)
k.GetStdHandle.argtypes, k.GetStdHandle.restype = [wintypes.DWORD], wintypes.HANDLE
k.GetConsoleMode.argtypes = [wintypes.HANDLE, ctypes.POINTER(wintypes.DWORD)]
k.SetConsoleMode.argtypes = [wintypes.HANDLE, wintypes.DWORD]
k.ReadConsoleW.argtypes = [wintypes.HANDLE, ctypes.c_void_p, wintypes.DWORD, ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
conin, conout = (k.GetStdHandle(wintypes.DWORD(n & 0xFFFFFFFF)) for n in (-10, -11))
chunks = queue.Queue()
waiting = []


def mode(handle, new=None):
    if new is not None and not k.SetConsoleMode(handle, new):
        raise ctypes.WinError(ctypes.get_last_error())
    old = wintypes.DWORD()
    if not k.GetConsoleMode(handle, ctypes.byref(old)):
        raise ctypes.WinError(ctypes.get_last_error())
    return old.value


def setraw(_fd):
    mode(conin, 0x0200)  # only ENABLE_VIRTUAL_TERMINAL_INPUT
    mode(conout, 0x1 | 0x2 | 0x4 | 0x8)  # escape sequences, and no newline translation
    threading.Thread(target=pump, daemon=True).start()


def pump():
    buf, n = ctypes.create_unicode_buffer(4096), wintypes.DWORD()
    while k.ReadConsoleW(conin, buf, 4096, ctypes.byref(n), None):
        if n.value:
            chunks.put(buf[:n.value].encode("utf-8", "surrogatepass"))


def select(fds, _w, _x, timeout=None):
    if not waiting:
        try:
            waiting.append(chunks.get(timeout=timeout))
        except queue.Empty:
            return [], [], []
    return fds, [], []


saved = (mode(conin), mode(conout))
sys.modules["termios"] = types.SimpleNamespace(
    tcgetattr=lambda fd: saved, TCSADRAIN=0,
    tcsetattr=lambda fd, when, old: (mode(conin, old[0]), mode(conout, old[1])))
sys.modules["tty"] = types.SimpleNamespace(setraw=setraw)
sys.modules["select"] = types.SimpleNamespace(select=select)
real_read = os.read
os.read = lambda fd, n: waiting.pop() if fd == 0 else real_read(fd, n)

demo, *log = sys.argv[1:]
sys.argv = [demo]
if log:
    os.environ["DEMO_LOG"] = log[0]  # an argument, because Windows Terminal makes a new environment
try:
    runpy.run_path(demo, run_name="__main__")
finally:
    if log:
        time.sleep(15)
