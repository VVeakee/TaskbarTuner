// 小工具：按标题子串找顶层窗口，做最大化/还原，用于复现"最大化触发任务栏透明丢失"
// 用法: winact.exe list
//       winact.exe max    <标题子串>
//       winact.exe restore <标题子串>
//       winact.exe min    <标题子串>
#include <windows.h>
#include <stdio.h>
#include <string.h>

static wchar_t g_needle[256];
static HWND    g_hit = nullptr;

static BOOL CALLBACK EnumProc(HWND h, LPARAM)
{
    if (!IsWindowVisible(h)) return TRUE;
    wchar_t title[512] = {};
    GetWindowTextW(h, title, 512);
    if (!title[0]) return TRUE;
    if (wcsstr(title, g_needle)) {
        // 取最外层的、有标题的、非 tool window 的
        if (GetWindow(h, GW_OWNER) == nullptr &&
            !(GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) {
            g_hit = h;
            return FALSE;
        }
    }
    return TRUE;
}

int wmain(int argc, wchar_t** argv)
{
    if (argc >= 2 && _wcsicmp(argv[1], L"list") == 0) {
        struct L { static BOOL CALLBACK F(HWND h, LPARAM) {
            if (!IsWindowVisible(h)) return TRUE;
            wchar_t t[512] = {};
            GetWindowTextW(h, t, 512);
            if (!t[0]) return TRUE;
            RECT r = {};
            GetWindowRect(h, &r);
            wprintf(L"%p  %4dx%-4d  %s\n", (void*)h, (int)(r.right - r.left),
                    (int)(r.bottom - r.top), t);
            return TRUE;
        } };
        printf("--- windows ---\n");
        EnumWindows(L::F, 0);
        return 0;
    }


    // 模拟会话解锁：给 TaskbarTuner 主窗口投递 WM_WTSSESSION_CHANGE
    if (argc >= 2 && _wcsicmp(argv[1], L"wts") == 0) {
        HWND t = FindWindowW(L"TaskbarTunerWnd", nullptr);
        if (!t) { printf("TaskbarTuner not running\n"); return 1; }
        PostMessageW(t, 0x02B1 /*WM_WTSSESSION_CHANGE*/, 0x0008 /*WTS_SESSION_UNLOCK*/, 0);
        printf("posted WM_WTSSESSION_CHANGE(WTS_SESSION_UNLOCK) -> %p\n", (void*)t);
        return 0;
    }

    if (argc < 3) {
        printf("usage: winact.exe list | max|restore|min <title> | wts\n");
        return 2;
    }

    wcsncpy_s(g_needle, argv[2], _TRUNCATE);
    EnumWindows(EnumProc, 0);
    if (!g_hit) { printf("window not found\n"); return 1; }

    wchar_t title[512] = {};
    GetWindowTextW(g_hit, title, 512);

    if (_wcsicmp(argv[1], L"max") == 0) {
        ShowWindow(g_hit, SW_MAXIMIZE);
        printf("maximized: %ls\n", title);
    } else if (_wcsicmp(argv[1], L"restore") == 0) {
        ShowWindow(g_hit, SW_RESTORE);
        printf("restored: %ls\n", title);
    } else if (_wcsicmp(argv[1], L"min") == 0) {
        ShowWindow(g_hit, SW_MINIMIZE);
        printf("minimized: %ls\n", title);
    } else {
        printf("unknown action\n");
        return 2;
    }
    return 0;
}
