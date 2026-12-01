// helper: post a message to a window found by class name (top-level or child)
#define _WIN32_WINNT 0x0A00
#define WINVER       0x0A00
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>

static const wchar_t* g_target = nullptr;
static HWND g_found = nullptr;

static BOOL CALLBACK Rec(HWND h, LPARAM)
{
    if (g_found) return FALSE;
    wchar_t cls[128] = {0};
    GetClassNameW(h, cls, 128);
    if (wcscmp(cls, g_target) == 0) { g_found = h; return FALSE; }
    EnumChildWindows(h, Rec, 0);
    return TRUE;
}

int main(int argc, char** argv)
{
    if (argc < 3) { printf("usage: wtool <class> <msg_hex>\n"); return 2; }
    wchar_t cls[128] = {0};
    MultiByteToWideChar(CP_ACP, 0, argv[1], -1, cls, 128);
    UINT msg = (UINT)strtoul(argv[2], nullptr, 16);

    g_target = cls;
    EnumWindows(Rec, 0);
    if (!g_found) { printf("not found: %ls\n", cls); return 1; }

    PostMessageW(g_found, msg, 0, 0);
    printf("posted 0x%X to %ls hwnd=%p\n", msg, cls, (void*)g_found);
    return 0;
}
