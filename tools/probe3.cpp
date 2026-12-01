// read-only probe v3: progman / workerw tree, visibility chain
#define _WIN32_WINNT 0x0A00
#define WINVER       0x0A00
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <stdio.h>

static void Dump(HWND h, int depth)
{
    wchar_t cls[128] = {0};
    GetClassNameW(h, cls, 128);
    RECT r; GetWindowRect(h, &r);
    LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE);
    for (int i = 0; i < depth; i++) printf("  ");
    printf("%-26ls L=%6ld R=%6ld W=%5ld  vis=%d WS_VIS=%d\n", cls,
        r.left, r.right, r.right - r.left, IsWindowVisible(h), (style & WS_VISIBLE) ? 1 : 0);
    if (depth >= 3) return;
    HWND c = nullptr;
    while ((c = FindWindowExW(h, c, nullptr, nullptr)) != nullptr) Dump(c, depth + 1);
}

static BOOL CALLBACK Top(HWND h, LPARAM)
{
    wchar_t cls[128] = {0};
    GetClassNameW(h, cls, 128);
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0) {
        Dump(h, 0);
        printf("\n");
    }
    return TRUE;
}

int main()
{
    HMODULE u = GetModuleHandleW(L"user32.dll");
    typedef BOOL(WINAPI* PFN)(void*);
    PFN p = (PFN)GetProcAddress(u, "SetProcessDpiAwarenessContext");
    if (p) p((void*)-4);

    EnumWindows(Top, 0);

    printf("=== detail of each TaskbarTunerWall parent ===\n");
    return 0;
}
