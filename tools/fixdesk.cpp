// desktop-layer repair tool: list / hide fullscreen WorkerW / re-apply wallpaper
#define _WIN32_WINNT 0x0A00
#define WINVER       0x0A00
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

struct Info { HWND h; int w; int hgt; int vis; int kids; int hasDef; };

static BOOL CALLBACK Top(HWND h, LPARAM lp)
{
    wchar_t cls[128] = {0};
    GetClassNameW(h, cls, 128);
    if (wcscmp(cls, L"WorkerW") != 0) return TRUE;

    RECT r; GetWindowRect(h, &r);
    int w = (int)(r.right - r.left), ht = (int)(r.bottom - r.top);
    if (w < 800) return TRUE;                 // 小 WorkerW 是别的组件

    int kids = 0;
    HWND c = nullptr;
    while ((c = FindWindowExW(h, c, nullptr, nullptr)) != nullptr) ++kids;
    int hasDef = FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr) ? 1 : 0;

    printf("WorkerW hwnd=%p %dx%d vis=%d WS_VIS=%d kids=%d defview=%d\n",
        (void*)h, w, ht, IsWindowVisible(h),
        (GetWindowLongPtrW(h, GWL_STYLE) & WS_VISIBLE) ? 1 : 0, kids, hasDef);
    return TRUE;
}

int main(int argc, char** argv)
{
    HMODULE u = GetModuleHandleW(L"user32.dll");
    typedef BOOL(WINAPI* PFN)(void*);
    PFN p = (PFN)GetProcAddress(u, "SetProcessDpiAwarenessContext");
    if (p) p((void*)-4);

    const char* mode = (argc > 1) ? argv[1] : "list";

    if (strcmp(mode, "list") == 0) {
        EnumWindows(Top, 0);
        return 0;
    }

    if (strcmp(mode, "hide") == 0 && argc > 2) {
        HWND h = (HWND)(ULONG_PTR)_strtoui64(argv[2], nullptr, 16);
        if (!IsWindow(h)) { printf("bad hwnd %s\n", argv[2]); return 1; }
        ShowWindow(h, SW_HIDE);
        printf("hidden %p -> vis=%d\n", (void*)h, IsWindowVisible(h));
        return 0;
    }

    if (strcmp(mode, "hideempty") == 0) {
        // 隐藏"全屏、当前可见、没有 SHELLDLL_DefView"的空 WorkerW（就是我们显示过的那层）
        struct Ctx { int n; } ctx = { 0 };
        struct L { static BOOL CALLBACK P(HWND h, LPARAM lp) {
            RECT r; GetWindowRect(h, &r);
            if (r.right - r.left < 800) return TRUE;
            if (!IsWindowVisible(h)) return TRUE;
            if (FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr)) return TRUE;
            int kids = 0; HWND c = nullptr;
            while ((c = FindWindowExW(h, c, nullptr, nullptr)) != nullptr) ++kids;
            if (kids > 0) return TRUE;
            ShowWindow(h, SW_HIDE);
            printf("hid empty WorkerW %p -> vis=%d\n", (void*)h, IsWindowVisible(h));
            ++reinterpret_cast<int*>(lp)[0];
            return TRUE;
        } };
        EnumWindows(L::P, reinterpret_cast<LPARAM>(&ctx.n));
        printf("total hidden %d\n", ctx.n);
        return 0;
    }

    if (strcmp(mode, "refresh") == 0) {
        wchar_t path[1024] = {0};
        DWORD sz = sizeof(path) - 2;
        HKEY k = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Control Panel\\Desktop", 0, KEY_READ, &k) == 0) {
            RegQueryValueExW(k, L"WallPaper", nullptr, nullptr, (LPBYTE)path, &sz);
            RegCloseKey(k);
        }
        printf("wallpaper = %ls\n", path[0] ? path : L"(empty)");
        BOOL ok = SystemParametersInfoW(SPI_SETDESKWALLPAPER, 0,
                                        path[0] ? path : nullptr,
                                        SPIF_UPDATEINIFILE | SPIF_SENDCHANGE);
        printf("refresh -> %d (err=%lu)\n", ok ? 1 : 0, GetLastError());
        return 0;
    }

    printf("usage: fixdesk list | hide <hwnd-hex> | hideempty | refresh\n");
    return 2;
}
