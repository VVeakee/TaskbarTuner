import ctypes, sys, time
from ctypes import wintypes
from PIL import ImageGrab, ImageChops, ImageStat

# 物理像素，别被 DPI 缩放
try:
    ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception:
    ctypes.windll.user32.SetProcessDPIAware()

class RECT(ctypes.Structure):
    _fields_ = [("left", ctypes.c_long), ("top", ctypes.c_long),
                ("right", ctypes.c_long), ("bottom", ctypes.c_long)]

class MONITORINFO(ctypes.Structure):
    _fields_ = [("cbSize", wintypes.DWORD), ("rcMonitor", RECT),
                ("rcWork", RECT), ("dwFlags", wintypes.DWORD)]

mons = []
PROC = ctypes.WINFUNCTYPE(ctypes.c_int, wintypes.HMONITOR, wintypes.HDC,
                          ctypes.POINTER(RECT), wintypes.LPARAM)

def _cb(h, hdc, r, lp):
    mi = MONITORINFO()
    mi.cbSize = ctypes.sizeof(mi)
    if ctypes.windll.user32.GetMonitorInfoW(h, ctypes.byref(mi)):
        m = mi.rcMonitor
        mons.append((m.left, m.top, m.right, m.bottom, bool(mi.dwFlags & 1)))
    return 1

ctypes.windll.user32.EnumDisplayMonitors(0, 0, PROC(_cb), 0)
mons.sort(key=lambda x: (not x[4], x[0]))          # 主屏在前

def shot():
    out = []
    for (l, t, r, b, prim) in mons:
        out.append(ImageGrab.grab(bbox=(l, t, r, b), all_screens=True))
    return out

tag = sys.argv[1] if len(sys.argv) > 1 else "run"
gap = float(sys.argv[2]) if len(sys.argv) > 2 else 1.5

a = shot()
time.sleep(gap)
b = shot()

for i, ((l, t, r, b2, prim), ia, ib) in enumerate(zip(mons, a, b)):
    d = ImageChops.difference(ia.convert("RGB"), ib.convert("RGB"))
    st = ImageStat.Stat(d)
    mean = sum(st.mean) / 3.0
    mx = max(st.extrema[j][1] for j in range(3))
    label = "primary" if prim else "secondary"
    verdict = "PLAYING" if mean > 0.05 else "STATIC"
    print(f"[{tag}] mon{i} {label} {r-l}x{b2-t}  meandiff={mean:.3f} max={mx}  -> {verdict}")
