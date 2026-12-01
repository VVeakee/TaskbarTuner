// read-only probe v2: dump taskbar window trees with rects, DPI aware.
#include <windows.h>
#include <stdio.h>

typedef BOOL(WINAPI* PFN_SetCtx)(void*);

static void Dump(HWND h, int depth)
{
    wchar_t cls[128] = {0};
    GetClassNameW(h, cls, 128);
    RECT r; GetWindowRect(h, &r);
    for (int i = 0; i < depth; i++) printf("  ");
    printf("%-28ls L=%6ld R=%6ld W=%5ld ctr=%6ld vis=%d\n", cls,
        r.left, r.right, r.right - r.left, (r.left + r.right) / 2, IsWindowVisible(h));
    HWND c = nullptr;
    while ((c = FindWindowExW(h, c, nullptr, nullptr)) != nullptr) {
        if (depth < 3) Dump(c, depth + 1);
    }
}

static BOOL CALLBACK ScanTop(HWND h, LPARAM)
{
    wchar_t cls[128] = {0};
    GetClassNameW(h, cls, 128);
    if (wcscmp(cls, L"TaskbarTunerWall") == 0) {
        RECT r; GetWindowRect(h, &r);
        printf("FOUND top-level TaskbarTunerWall L=%ld T=%ld W=%ld H=%ld vis=%d\n",
            r.left, r.top, r.right - r.left, r.bottom - r.top, IsWindowVisible(h));
    }
    HWND c = nullptr;
    while ((c = FindWindowExW(h, c, nullptr, nullptr)) != nullptr) {
        wchar_t cc[128] = {0};
        GetClassNameW(c, cc, 128);
        if (wcscmp(cc, L"TaskbarTunerWall") == 0) {
            RECT r; GetWindowRect(c, &r);
            printf("FOUND child TaskbarTunerWall(parent %ls) L=%ld T=%ld W=%ld H=%ld vis=%d\n",
                cls, r.left, r.top, r.right - r.left, r.bottom - r.top, IsWindowVisible(c));
            HWND g = FindWindowExW(c, nullptr, nullptr, nullptr);
            if (g) {
                wchar_t gc[128] = {0}; GetClassNameW(g, gc, 128);
                RECT gr; GetWindowRect(g, &gr);
                printf("   video grandchild %ls W=%ld H=%ld vis=%d\n", gc,
                    gr.right - gr.left, gr.bottom - gr.top, IsWindowVisible(g));
            }
        }
    }
    return TRUE;
}

int main()
{
    HMODULE u = GetModuleHandleW(L"user32.dll");
    PFN_SetCtx p = (PFN_SetCtx)GetProcAddress(u, "SetProcessDpiAwarenessContext");
    if (p) p((void*)-4);  // PER_MONITOR_AWARE_V2

    printf("screen %dx%d\n", GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN));
    printf("virtual screen L=%d T=%d W=%d H=%d\n",
        GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
        GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));

    HWND t = FindWindowW(L"Shell_TrayWnd", nullptr);
    printf("\n=== Shell_TrayWnd ===\n");
    if (t) Dump(t, 0); else printf("none\n");

    HWND s = nullptr; int i = 0;
    while ((s = FindWindowExW(nullptr, s, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr) {
        printf("\n=== Shell_SecondaryTrayWnd #%d ===\n", ++i);
        Dump(s, 0);
    }

    printf("\n=== wallpaper windows ===\n");
    EnumWindows(ScanTop, 0);
    printf("\n=== end ===\n");
    return 0;
}
