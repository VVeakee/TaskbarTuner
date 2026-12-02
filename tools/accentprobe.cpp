// accentprobe - 读/写任务栏的 accent(透明) 状态，用来验证
// GetWindowCompositionAttribute 是否能可靠读回我们设的状态。
//
// 用法:
//   accentprobe get            打印两台任务栏当前 accent
//   accentprobe set <state>    设置 (0=关 1=渐变 2=透明渐变 3=模糊 4=亚克力)
//   accentprobe watch          每 500ms 打印一次，观察何时丢失
#include <windows.h>
#include <cstdio>

struct ACCENT_POLICY {
    int   nAccentState;
    int   nFlags;
    int   nColor;
    int   nAnimationId;
};

struct WINDOWCOMPOSITIONATTRIBDATA {
    int    nAttribute;
    PVOID  pvData;
    SIZE_T ulDataSize;
};

const int WCA_ACCENT_POLICY = 19;

typedef BOOL (WINAPI *PFN_Set)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);
typedef BOOL (WINAPI *PFN_Get)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);

static PFN_Set g_set = nullptr;
static PFN_Get g_get = nullptr;

static const char* StateName(int s)
{
    switch (s) {
    case 0: return "DISABLED";
    case 1: return "GRADIENT";
    case 2: return "TRANSPARENTGRADIENT";
    case 3: return "BLURBEHIND";
    case 4: return "ACRYLIC";
    case 5: return "INVALID";
    default: return "?";
    }
}

static void Report(HWND h, const char* tag)
{
    if (!h) { printf("%-10s <window not found>\n", tag); return; }

    ACCENT_POLICY ap = {};
    WINDOWCOMPOSITIONATTRIBDATA d = {};
    d.nAttribute = WCA_ACCENT_POLICY;
    d.pvData = &ap;
    d.ulDataSize = sizeof(ap);

    BOOL ok = g_get ? g_get(h, &d) : FALSE;

    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    RECT r = {};
    GetWindowRect(h, &r);

    printf("%-10s hwnd=%p class=%ls rect=(%ld,%ld)-(%ld,%ld) get=%d state=%d(%s) color=0x%08X flags=%d\n",
           tag, (void*)h, cls, r.left, r.top, r.right, r.bottom,
           ok, ap.nAccentState, StateName(ap.nAccentState),
           static_cast<unsigned>(ap.nColor), ap.nFlags);
}

static HWND g_sec[8] = {};
static int  g_secN = 0;

static BOOL CALLBACK EnumSec(HWND h, LPARAM)
{
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    if (wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 && g_secN < 8)
        g_sec[g_secN++] = h;
    return TRUE;
}

static void ScanAll(bool verbose)
{
    if (!verbose) return;
    HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
    Report(tb, "primary");
    g_secN = 0;
    EnumWindows(EnumSec, 0);
    for (int i = 0; i < g_secN; ++i) {
        char tag[32];
        sprintf_s(tag, "secondary%d", i);
        Report(g_sec[i], tag);
    }
}

static void Apply(HWND h, int state, DWORD color)
{
    ACCENT_POLICY ap = {};
    ap.nAccentState = state;
    ap.nFlags = 2;
    ap.nColor = static_cast<int>(color);
    WINDOWCOMPOSITIONATTRIBDATA d = {};
    d.nAttribute = WCA_ACCENT_POLICY;
    d.pvData = &ap;
    d.ulDataSize = sizeof(ap);
    if (g_set) g_set(h, &d);
}

int main(int argc, char** argv)
{
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    g_set = reinterpret_cast<PFN_Set>(GetProcAddress(user32, "SetWindowCompositionAttribute"));
    g_get = reinterpret_cast<PFN_Get>(GetProcAddress(user32, "GetWindowCompositionAttribute"));

    printf("SetWindowCompositionAttribute  = %p\n", (void*)g_set);
    printf("GetWindowCompositionAttribute  = %p\n", (void*)g_get);
    if (!g_set) { printf("cannot resolve SetWCA\n"); return 1; }
    if (!g_get) printf("WARN: GetWCA missing - read-back will fail\n");

    const char* cmd = (argc > 1) ? argv[1] : "get";

    HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
    g_secN = 0;
    EnumWindows(EnumSec, 0);

    if (strcmp(cmd, "get") == 0) {
        Report(tb, "primary");
        for (int i = 0; i < g_secN; ++i) {
            char tag[32];
            sprintf_s(tag, "secondary%d", i);
            Report(g_sec[i], tag);
        }
        return 0;
    }

    if (strcmp(cmd, "set") == 0) {
        int state = (argc > 2) ? atoi(argv[2]) : 2;
        DWORD color = (state == 2) ? 0x00000000 : (state == 3 ? 0x99000000 : 0xCC000000);
        printf("--- before ---\n"); ScanAll(true);
        Apply(tb, state, color);
        for (int i = 0; i < g_secN; ++i) Apply(g_sec[i], state, color);
        Sleep(300);
        printf("--- after set %d ---\n", state); ScanAll(true);
        return 0;
    }

    if (strcmp(cmd, "setp") == 0 || strcmp(cmd, "sets") == 0) {
        int state = (argc > 2) ? atoi(argv[2]) : 2;
        DWORD color = (state == 2) ? 0x00000000 : (state == 3 ? 0x99000000 : 0xCC000000);
        if (cmd[3] == 'p') { Apply(tb, state, color); printf("primary <- %d\n", state); }
        else {
            for (int i = 0; i < g_secN; ++i) Apply(g_sec[i], state, color);
            printf("secondary x%d <- %d\n", g_secN, state);
        }
        return 0;
    }

    if (strcmp(cmd, "setraw") == 0) {
        int state = (argc > 2) ? atoi(argv[2]) : 1;
        DWORD color = (argc > 3) ? (DWORD)strtoul(argv[3], nullptr, 16) : 0xFF202020;
        Apply(tb, state, color);
        for (int i = 0; i < g_secN; ++i) Apply(g_sec[i], state, color);
        printf("primary+secondary <- state=%d color=0x%08X\n", state, (unsigned)color);
        return 0;
    }

    if (strcmp(cmd, "watch") == 0) {
        for (int n = 0; n < 120; ++n) {
            printf("[%02d] ", n);
            fflush(stdout);
            HWND t = FindWindowW(L"Shell_TrayWnd", nullptr);
            ACCENT_POLICY ap = {};
            WINDOWCOMPOSITIONATTRIBDATA d = {};
            d.nAttribute = WCA_ACCENT_POLICY;
            d.pvData = &ap;
            d.ulDataSize = sizeof(ap);
            BOOL ok = (t && g_get) ? g_get(t, &d) : FALSE;
            printf("primary get=%d state=%d(%s)", ok, ap.nAccentState, StateName(ap.nAccentState));
            g_secN = 0;
            EnumWindows(EnumSec, 0);
            for (int i = 0; i < g_secN; ++i) {
                ACCENT_POLICY a2 = {};
                WINDOWCOMPOSITIONATTRIBDATA d2 = {};
                d2.nAttribute = WCA_ACCENT_POLICY;
                d2.pvData = &a2;
                d2.ulDataSize = sizeof(a2);
                BOOL ok2 = g_get ? g_get(g_sec[i], &d2) : FALSE;
                printf("  sec%d get=%d state=%d(%s)", i, ok2, a2.nAccentState, StateName(a2.nAccentState));
            }
            printf("\n");
            fflush(stdout);
            Sleep(500);
        }
        return 0;
    }

    printf("unknown command: %s\n", cmd);
    return 1;
}
