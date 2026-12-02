// 造一个覆盖主屏的无边框全屏窗口，停留 N 毫秒后关闭。
// 用来验证"全屏程序进出是否会把任务栏透明冲掉"。
// 用法: fullscreen.exe [毫秒=2500]
#include <windows.h>
#include <stdio.h>

static bool g_done = false;

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_DESTROY) { g_done = true; PostQuitMessage(0); return 0; }
    return DefWindowProcW(h, m, w, l);
}

int wmain(int argc, wchar_t** argv)
{
    int ms = (argc > 1) ? _wtoi(argv[1]) : 2500;
    if (ms < 500) ms = 500;

    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"FsProbeWnd";
    RegisterClassExW(&wc);

    HMONITOR mon = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi = { sizeof(mi) };
    GetMonitorInfoW(mon, &mi);

    HWND h = CreateWindowExW(WS_EX_TOPMOST, L"FsProbeWnd", L"fullscreen-probe",
                             WS_POPUP | WS_VISIBLE,
                             mi.rcMonitor.left, mi.rcMonitor.top,
                             mi.rcMonitor.right - mi.rcMonitor.left,
                             mi.rcMonitor.bottom - mi.rcMonitor.top,
                             nullptr, nullptr, hInst, nullptr);
    if (!h) { printf("create failed %lu\n", GetLastError()); return 1; }

    ShowWindow(h, SW_SHOW);
    SetForegroundWindow(h);
    printf("fullscreen up for %d ms\n", ms);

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
