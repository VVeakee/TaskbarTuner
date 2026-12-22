// 造一个覆盖指定屏幕的无边框全屏窗口，停留 N 毫秒后关闭。
// 用来验证"全屏程序进出是否会把任务栏透明/动态壁纸冲掉"。
// 用法: fullscreen.exe [毫秒=2500] [屏幕序号=0] [popup|max]
#include <windows.h>
#include <stdio.h>

static bool g_done = false;

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_DESTROY) { g_done = true; PostQuitMessage(0); return 0; }
    return DefWindowProcW(h, m, w, l);
}

struct MonPick { int want; int idx; HMONITOR hit; };

static BOOL CALLBACK PickMonProc(HMONITOR hm, HDC, LPRECT, LPARAM lp)
{
    MonPick* p = reinterpret_cast<MonPick*>(lp);
    if (p->idx++ == p->want) { p->hit = hm; return FALSE; }
    return TRUE;
}

int wmain(int argc, wchar_t** argv)
{
    int ms  = (argc > 1) ? _wtoi(argv[1]) : 2500;
    int mon = (argc > 2) ? _wtoi(argv[2]) : 0;
    if (ms < 500) ms = 500;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"FsProbeWnd";
    RegisterClassExW(&wc);

    MonPick pick = { mon, 0, nullptr };
    EnumDisplayMonitors(nullptr, nullptr, PickMonProc, reinterpret_cast<LPARAM>(&pick));
    HMONITOR hm = pick.hit ? pick.hit : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);

    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(hm, &mi);

    HWND h = nullptr;
    bool maxMode = (argc > 3) && _wcsicmp(argv[3], L"max") == 0;

    if (maxMode) {
        // 普通带标题栏窗口 + 最大化：和用户实际点"最大化"一致，
        // 只铺满工作区（不盖住任务栏），而不是无边框全屏弹窗。
        h = CreateWindowExW(WS_EX_APPWINDOW, L"FsProbeWnd", L"maximized-probe",
                            WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                            mi.rcWork.left, mi.rcWork.top,
                            mi.rcWork.right - mi.rcWork.left,
                            mi.rcWork.bottom - mi.rcWork.top,
                            nullptr, nullptr, hInst, nullptr);
        if (h) {
            ShowWindow(h, SW_MAXIMIZE);
            SetForegroundWindow(h);
            WINDOWPLACEMENT wp = { sizeof(wp) };
            GetWindowPlacement(h, &wp);
            printf("%s on %ld,%ld for %d ms (placement=%d, max=%d)\n",
                   wp.showCmd == SW_SHOWMAXIMIZED ? "MAXIMIZED" : "window",
                   mi.rcMonitor.left, mi.rcMonitor.top, ms, wp.showCmd,
                   IsZoomed(h) ? 1 : 0);
        }
    } else {
        h = CreateWindowExW(WS_EX_TOPMOST, L"FsProbeWnd", L"fullscreen-probe",
                            WS_POPUP | WS_VISIBLE,
                            mi.rcMonitor.left, mi.rcMonitor.top,
                            mi.rcMonitor.right - mi.rcMonitor.left,
                            mi.rcMonitor.bottom - mi.rcMonitor.top,
                            nullptr, nullptr, hInst, nullptr);
        if (h) {
            ShowWindow(h, SW_SHOW);
            SetForegroundWindow(h);
            printf("fullscreen up on %ld,%ld %ldx%ld for %d ms\n",
                   mi.rcMonitor.left, mi.rcMonitor.top,
                   mi.rcMonitor.right - mi.rcMonitor.left,
                   mi.rcMonitor.bottom - mi.rcMonitor.top, ms);
        }
    }
    if (!h) { printf("create failed %lu\n", GetLastError()); return 1; }

    DWORD t0 = GetTickCount();
    MSG msg;
    while (!g_done && GetTickCount() - t0 < (DWORD)ms) {
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        Sleep(20);
    }

    DestroyWindow(h);
    printf("fullscreen closed\n");
    return 0;
}
