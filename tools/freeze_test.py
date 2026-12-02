import ctypes, subprocess, time, sys
from PIL import ImageGrab, ImageChops, ImageStat

try:
    ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception:
    ctypes.windll.user32.SetProcessDPIAware()

BOX = (0, 0, 1920, 1080)          # 主屏

def grab():
    return ImageGrab.grab(bbox=BOX, all_screens=True).convert("RGB")

def diff(x, y):
    st = ImageStat.Stat(ImageChops.difference(x, y))
    return sum(st.mean) / 3.0

a = grab()
p = subprocess.Popen(["tools/out/fullscreen.exe", "6000"],
                     stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
time.sleep(2.0)
during = grab()
st = ImageStat.Stat(during)
print("覆盖中亮度 = %.1f（接近 0 说明黑窗确实盖住了）" % (sum(st.mean) / 3.0))
p.wait()
b1 = grab()
time.sleep(0.5)
b2 = grab()

print("揭开瞬时 vs 盖住前 : %.3f" % diff(a, b1))
print("揭开 0.5s vs 盖住前 : %.3f" % diff(a, b2))
print("揭开瞬时 vs 0.5s   : %.3f" % diff(b1, b2))
