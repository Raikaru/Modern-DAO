"""Send gameplay inputs only to the focused game in the runner's private Xvfb."""
import ctypes as c
import os
import time


class Controls:
    def __init__(self, slow_input=False):
        if os.environ.get("DAO_PRIVATE_XVFB") != "1" or not os.environ.get("XAUTHORITY"):
            raise RuntimeError("Use the benchmark runner with xvfb-run")
        self.slow_input = slow_input
        self.x = x = c.CDLL("libX11.so.6")
        self.test = c.CDLL("libXtst.so.6")
        x.XOpenDisplay.restype = c.c_void_p
        x.XDefaultRootWindow.restype = c.c_ulong
        self.display = d = c.c_void_p(x.XOpenDisplay(None))
        if not d:
            raise RuntimeError("Cannot open the private X display")
        self.window = self.focused_window()

        title = c.c_char_p()
        prop = x.XInternAtom(d, b"_NET_WM_NAME", 0)
        typ, fmt, n, rest = c.c_ulong(), c.c_int(), c.c_ulong(), c.c_ulong()
        err = x.XGetWindowProperty(d, self.window, prop, 0, 100, 0, 0, c.byref(typ),
                                   c.byref(fmt), c.byref(n), c.byref(rest), c.byref(title))
        try:
            if err or title.value != b"Dragon Age: Origins":
                raise RuntimeError("Game does not have focus")
        finally:
            if title:
                x.XFree(title)
        child = c.c_ulong()
        self.left, self.top = c.c_int(), c.c_int()
        root = c.c_ulong(x.XDefaultRootWindow(d))
        if not x.XTranslateCoordinates(d, self.window, root, 0, 0, c.byref(self.left),
                                       c.byref(self.top), c.byref(child)):
            raise RuntimeError("Missing game window geometry")
        # Slow software smoke tests hold I past X11's key-repeat delay.
        # One key press must toggle the inventory exactly once. This server
        # was started solely for the current trial and exits with it.
        if self.slow_input:
            x.XAutoRepeatOff(d)
            x.XSync(d, 0)

    def focused_window(self):
        win, revert = c.c_ulong(), c.c_int()
        if not self.x.XGetInputFocus(self.display, c.byref(win), c.byref(revert)) or win.value <= 1:
            raise RuntimeError("No game window on the private display")
        return win

    def send(self, fn, *args):
        if self.focused_window().value != self.window.value:
            raise RuntimeError("Game lost focus")
        if not fn(self.display, *args, c.c_ulong(0)):
            raise RuntimeError("XTest input failed")
        self.x.XSync(self.display, 0)

    def move(self, x, y):
        self.send(self.test.XTestFakeMotionEvent, -1, self.left.value + x, self.top.value + y)

    def click(self, x, y):
        self.move(x, y)
        delay = 1.25 if self.slow_input else .32
        time.sleep(delay)
        for down in (1, 0):
            self.send(self.test.XTestFakeButtonEvent, 1, down)
            time.sleep(delay)

    def key(self, key, down=None):
        code = self.x.XKeysymToKeycode(self.display, ord(key))
        for value in ((1, 0) if down is None else (int(down),)):
            self.send(self.test.XTestFakeKeyEvent, code, value)
            if down is None:
                time.sleep(1.8 if self.slow_input else .24)

    def close(self):
        # XClientMessageEvent on 64-bit Linux. Ask SDL to exit through its
        # normal event loop so the layer can retire pending query results.
        event = (c.c_long * 24)()
        event[0] = 33
        event[3] = self.display.value
        event[4] = self.window.value
        event[5] = self.x.XInternAtom(self.display, b"WM_PROTOCOLS", 0)
        event[6] = 32
        event[7] = self.x.XInternAtom(self.display, b"WM_DELETE_WINDOW", 0)
        self.x.XSendEvent(self.display, self.window, 0, 0, c.byref(event))
        self.x.XSync(self.display, 0)
        self.x.XCloseDisplay(self.display)
