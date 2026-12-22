"""覆盖测试：用 popup（无边框全屏）或 max（普通窗口最大化）盖住某块屏，
判断被盖住的这段时间壁纸到底有没有在走。

判据是自校准的：
  dNormal = 正常播放 8 秒的帧差（参考值）
  dCover  = 盖上瞬间那一帧 vs 揭开后第一帧的帧差
播放没停 → dCover ≈ dNormal（画面往前走了 8 秒）
被冻住   → dCover ≈ 0（揭开还是盖上时那张）

用法: python tools/freeze_test.py [屏幕序号=0] [max|popup] [毫秒=8000]
屏幕序号用 EnumDisplayMonitors 的原始顺序（0 通常是坐标最左那块）。
"""
import ctypes, subprocess, sys, time
from ctypes import wintypes
from PIL import ImageGrab, ImageChops, ImageStat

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

idx  = int(sys.argv[1]) if len(sys.argv) > 1 else 0
mode = sys.argv[2] if len(sys.argv) > 2 else "max"
ms   = int(sys.argv[3]) if len(sys.argv) > 3 else 8000

if idx >= len(mons):
    sys.exit(f"只有 {len(mons)} 块屏")

l, t, r, b, prim = mons[idx]
BOX = (l, t, r, b)
print(f"目标屏#{idx} {'主屏' if prim else '副屏'} {l},{t} {r-l}x{b-t}  模式={mode}  时长={ms}ms")

def grab():
    return ImageGrab.grab(bbox=BOX, all_screens=True).convert("RGB")

def bright(im):
    return sum(ImageStat.Stat(im).mean) / 3.0

def diff(x, y):
    return sum(ImageStat.Stat(ImageChops.difference(x, y)).mean) / 3.0

# 1) 参考：正常播放相同长度时间会变多少
f0 = grab()
base = bright(f0)
time.sleep(ms / 1000.0)
f1 = grab()
dNormal = diff(f0, f1)
print(f"  [参考] 正常播放 {ms/1000:.0f}s 帧差 = {dNormal:.3f}")

# 2) 盖上，揭开，取第一张"不再是黑窗"的画面
before = grab()                     # 盖上瞬间的壁纸帧
base = bright(before)
p = subprocess.Popen(["tools/out/fullscreen.exe", str(ms), str(idx), mode],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(1.5)
during = grab()
print(f"  盖上中亮度 = {bright(during):.1f}（掩住前 {base:.1f}）")
p.wait()

after = None
t0 = time.time()
while time.time() - t0 < 3.0:
    shot = grab()
    if bright(shot) > base - 15:     # 已经不黑了，说明窗口撤了
        after = shot
        break
dCover = diff(before, after) if after is not None else -1

print(f"  盖上瞬间 vs 揭开第一帧 = {dCover:.3f}")
if dCover < 0:
    print("  判定: 取帧失败")
elif dCover > max(dNormal * 0.5, 0.05):
    print("  判定: 播放没停，画面往后走了")
else:
    print("  判定: 被冻住了（揭开还是盖上前那张）")
