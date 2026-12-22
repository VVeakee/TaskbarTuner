// TaskbarTuner - Windows 10 任务栏透明 + 图标居中
// 纯 Win32 + UI Automation，无第三方依赖
#define _WIN32_WINNT 0x0A00
#define WINVER       0x0A00
#define UNICODE
#define _UNICODE

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <uiautomation.h>
#include <wtsapi32.h>
#include <mfapi.h>
#include <mfplay.h>
#include <mfidl.h>
#include <string>
#include <vector>
#include <cstdio>
#include <cstdarg>
#include <cmath>

#include "resource.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uiautomationcore.lib")
#pragma comment(lib, "wtsapi32.lib")
#pragma comment(lib, "mfplay.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")

// ------------------------------------------------------------------
// 未公开 API：SetWindowCompositionAttribute
// ------------------------------------------------------------------
struct ACCENT_POLICY {
    int nAccentState;
    int nFlags;
    int nColor;        // ABGR
    int nAnimationId;
};

struct WINDOWCOMPOSITIONATTRIBDATA {
    int    nAttribute;
    PVOID  pvData;
    SIZE_T ulDataSize;
};

enum ACCENT_STATE {
    ACCENT_DISABLED                    = 0,
    ACCENT_ENABLE_GRADIENT             = 1,
    ACCENT_ENABLE_TRANSPARENTGRADIENT  = 2,
    ACCENT_ENABLE_BLURBEHIND           = 3,
    ACCENT_ENABLE_ACRYLICBLURBEHIND    = 4,
    ACCENT_INVALID_STATE               = 5
};

const int WCA_ACCENT_POLICY = 19;

typedef BOOL (WINAPI *PFN_SetWindowCompositionAttribute)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);
static PFN_SetWindowCompositionAttribute g_pSetWCA = nullptr;

// ------------------------------------------------------------------
// 常量
// ------------------------------------------------------------------
#define WM_TRAYICON      (WM_APP + 1)
#define WM_WP_LOOP       (WM_APP + 2)
#define WM_WP_READY      (WM_APP + 3)
#define WM_WP_ERROR      (WM_APP + 4)
#define WM_WP_CHECK      (WM_APP + 5)
#define WM_WP_TRANSCODE  (WM_APP + 12)
#define IDM_MODE_BASE    100
#define IDM_CENTER       200
#define IDM_AUTOSTART    201
#define IDM_EXIT         202
#define IDM_REFRESH      203
#define IDM_VERBOSE      204
#define IDM_WP_PICK      300
#define IDM_WP_STOP      301

// ------------------------------------------------------------------
// 状态
// ------------------------------------------------------------------
struct Config {
    int mode      = 2;   // 0 正常 1 透明 2 模糊 3 亚克力 4 不透明
    int center    = 1;
    int autostart = 0;
};

static Config        g_cfg;
static volatile LONG g_running = 1;
static HWND          g_hwnd = nullptr;
static HANDLE        g_centerThread = nullptr;
static HANDLE        g_watchThread  = nullptr;
static NOTIFYICONDATAW g_nid = {};
static UINT          g_taskbarCreatedMsg = 0;
static bool          g_trayAdded = false;
static std::wstring  g_iniPath;
static int           g_curState = ACCENT_DISABLED;
static DWORD         g_curColor = 0;
static DWORD         g_lastAppearanceMs = 0;
static DWORD         g_lastReapplyMs = 0;
static bool          g_verbose = false;

static IUIAutomation*           g_uia = nullptr;
static IUIAutomationTreeWalker* g_walker = nullptr;

// ------------------------------------------------------------------
// 动态壁纸状态
// ------------------------------------------------------------------
struct WallItem {
    HWND             hwnd   = nullptr;   // 挂在 WorkerW 下的窗口
    IMFPMediaPlayer* player = nullptr;
    RECT             mon    = {};
    LONG             vw     = 0;         // 视频原始宽
    LONG             vh     = 0;         // 视频原始高
    bool             ready  = false;     // 是否已收到就绪事件
    HRESULT          err    = S_OK;      // 该屏播放器的错误码
    LONGLONG         posNs  = -1;        // 上次采样到的播放位置（100ns）
    DWORD            posTick = 0;        // 位置开始不动的时间
    int              stuckN  = 0;        // 卡帧后已踢醒几次
};

static WallItem     g_wall[8];
static int          g_wallN = 0;
static HWND         g_wallHost = nullptr;
static bool         g_hostShownByUs = false;       // 宿主是我们强行显形的，退出要还原
static std::wstring g_wallPath;
static bool         g_mfUp = false;
static bool         g_wallCheckPending = false;   // 正在等"是否真的播起来"
static HRESULT      g_wallLastHr = S_OK;          // 最近一次启动失败的原因
static DWORD        g_wallRestartMs = 0;          // 上次"出错重启"的时间（限速用）
static int          g_wallRestartN = 0;           // 连续重启次数
static bool         g_wallRetryable = false;      // 最近一次失败是"环境未就绪"，可重试
static DWORD        g_wallRetryMs = 0;            // 上次重试启动的时间
static int          g_wallRetryN = 0;             // 连续重试次数（退避用）
static DWORD        g_watchQuietUntil = 0;        // 唤醒/显示切换后的看门狗静默截止
static DWORD        g_uiQuietUntil = 0;           // 唤醒后的居中线程静默截止

// ---- HEVC → H.264 转码缓存 ----
static HANDLE       g_tcThread = nullptr;
static HANDLE       g_tcProc   = nullptr;         // ffmpeg 子进程，退出时要杀掉
static volatile LONG g_tcBusy  = 0;
static std::wstring g_tcSrc, g_tcDst;
static bool         g_tcUserPicked = false;       // 用户手动选的才弹失败框，开机自愈不打扰
static bool         g_tcNoFfmpeg   = false;       // 需要转码但本机没有转码器（轻量版）

static std::wstring ResolvePlayable(const std::wstring& src);
static bool         StartTranscode(const std::wstring& src);
static void         KillTranscode();
static void         Balloon(const wchar_t* title, const wchar_t* text);


// ------------------------------------------------------------------
// 日志
// ------------------------------------------------------------------
static void Log(const char* fmt, ...)
{
    if (!g_verbose) return;
    std::wstring p = g_iniPath + L".log";
    FILE* f = nullptr;
    if (_wfopen_s(&f, p.c_str(), L"a") == 0 && f) {
        va_list ap;
        va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fprintf(f, "\n");
        fclose(f);
    }
}

// ------------------------------------------------------------------
// 配置
// ------------------------------------------------------------------
static std::wstring GetIniPath()
{
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring p = buf;
    size_t slash = p.find_last_of(L'\\');
    if (slash != std::wstring::npos)
        p = p.substr(0, slash + 1);
    return p + L"TaskbarTuner.ini";
}

static void LoadConfig()
{
    g_iniPath = GetIniPath();
    g_cfg.mode      = GetPrivateProfileIntW(L"Main", L"mode", 2, g_iniPath.c_str());
    g_cfg.center    = GetPrivateProfileIntW(L"Main", L"center", 1, g_iniPath.c_str());
    g_cfg.autostart = GetPrivateProfileIntW(L"Main", L"autostart", 0, g_iniPath.c_str());
    g_verbose       = GetPrivateProfileIntW(L"Main", L"verbose", 0, g_iniPath.c_str()) != 0;
    if (g_cfg.mode < 0 || g_cfg.mode > 4) g_cfg.mode = 2;

    wchar_t wp[MAX_PATH * 2] = {};
    GetPrivateProfileStringW(L"Main", L"wallpaper", L"", wp, ARRAYSIZE(wp), g_iniPath.c_str());
    g_wallPath = wp;
}

static void SaveConfig()
{
    wchar_t buf[16];
    wsprintfW(buf, L"%d", g_cfg.mode);
    WritePrivateProfileStringW(L"Main", L"mode", buf, g_iniPath.c_str());
    wsprintfW(buf, L"%d", g_cfg.center);
    WritePrivateProfileStringW(L"Main", L"center", buf, g_iniPath.c_str());
    wsprintfW(buf, L"%d", g_cfg.autostart);
    WritePrivateProfileStringW(L"Main", L"autostart", buf, g_iniPath.c_str());
    WritePrivateProfileStringW(L"Main", L"wallpaper", g_wallPath.c_str(), g_iniPath.c_str());
}

static void SetAutostart(bool on)
{
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_SET_VALUE, &key) != ERROR_SUCCESS)
        return;

    if (on) {
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        std::wstring val = L"\"";
        val += path;
        val += L"\"";
        RegSetValueExW(key, L"TaskbarTuner", 0, REG_SZ,
                       reinterpret_cast<const BYTE*>(val.c_str()),
                       static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(key, L"TaskbarTuner");
    }
    RegCloseKey(key);
}

// ------------------------------------------------------------------
// 透明 / 模糊 / 亚克力
// ------------------------------------------------------------------
static BOOL ApplyAccent(HWND hwnd, int state, DWORD color)
{
    if (!g_pSetWCA || !hwnd) return FALSE;

    ACCENT_POLICY ap;
    ap.nAccentState = state;
    ap.nFlags       = 2;
    ap.nColor       = static_cast<int>(color);
    ap.nAnimationId = 0;

    WINDOWCOMPOSITIONATTRIBDATA data;
    data.nAttribute  = WCA_ACCENT_POLICY;
    data.pvData      = &ap;
    data.ulDataSize  = sizeof(ap);

    return g_pSetWCA(hwnd, &data);
}

static BOOL CALLBACK EnumSecondaryProc(HWND hwnd, LPARAM)
{
    wchar_t cls[64] = {};
    GetClassNameW(hwnd, cls, 64);
    if (wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0)
        ApplyAccent(hwnd, g_curState, g_curColor);
    return TRUE;
}

static void ApplyAppearance()
{
    int   state = ACCENT_DISABLED;
    DWORD color = 0;

    switch (g_cfg.mode) {
    case 0:  state = ACCENT_DISABLED;                 color = 0x00000000; break;
    case 1:  state = ACCENT_ENABLE_TRANSPARENTGRADIENT; color = 0x00000000; break;
    case 2:  state = ACCENT_ENABLE_BLURBEHIND;        color = 0x99000000; break;
    case 3:  state = ACCENT_ENABLE_ACRYLICBLURBEHIND; color = 0xCC000000; break;
    case 4:  state = ACCENT_ENABLE_GRADIENT;          color = 0xFF202020; break;
    }

    g_curState = state;
    g_curColor = color;
    g_lastAppearanceMs = GetTickCount();
    g_lastReapplyMs    = g_lastAppearanceMs;   // 刚应用过，看门狗先歇一会，避免启动瞬间误判

    HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (tb) ApplyAccent(tb, state, color);
    EnumWindows(EnumSecondaryProc, 0);
}

// ------------------------------------------------------------------
// 动态壁纸：挂在 WorkerW 下，用 Media Foundation (mfplay) 播放
// ------------------------------------------------------------------
class WpCallback : public IMFPMediaPlayerCallback
{
    LONG m_ref = 1;
public:
    STDMETHOD_(ULONG, AddRef)() { return static_cast<ULONG>(InterlockedIncrement(&m_ref)); }

    STDMETHOD_(ULONG, Release)()
    {
        LONG r = InterlockedDecrement(&m_ref);
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    STDMETHOD(QueryInterface)(REFIID riid, void** ppv)
    {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IMFPMediaPlayerCallback) || riid == __uuidof(IUnknown)) {
            *ppv = static_cast<IMFPMediaPlayerCallback*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }

    STDMETHOD_(void, OnMediaPlayerEvent)(MFP_EVENT_HEADER* h)
    {
        if (!h) return;
        switch (h->eEventType) {
        case MFP_EVENT_TYPE_PLAYBACK_ENDED:
            // 不要在这个回调线程里操作播放器，丢回 UI 线程
            PostMessageW(g_hwnd, WM_WP_LOOP, reinterpret_cast<WPARAM>(h->pMediaPlayer), 0);
            break;
        case MFP_EVENT_TYPE_PLAY:
        case MFP_EVENT_TYPE_MEDIAITEM_SET:
            // 媒体真正就绪后才能取到视频尺寸，此时再算裁切
            PostMessageW(g_hwnd, WM_WP_READY, reinterpret_cast<WPARAM>(h->pMediaPlayer), 0);
            break;
        case MFP_EVENT_TYPE_ERROR:
            Log("wallpaper: media error hr=0x%08X", static_cast<unsigned>(h->hrEvent));
            PostMessageW(g_hwnd, WM_WP_ERROR, reinterpret_cast<WPARAM>(h->pMediaPlayer),
                         static_cast<LPARAM>(h->hrEvent));
            break;
        default:
            break;
        }
    }
};

// 找到能容纳壁纸的窗口：图标层(SHELLDLL_DefView)之后那个 WorkerW；
// 没有就发 0x052C 让 explorer 生成一个；再不行退回 Progman
static BOOL CALLBACK FindDefViewProc(HWND h, LPARAM lp)
{
    if (FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr)) {
        *reinterpret_cast<HWND*>(lp) = h;
        return FALSE;
    }
    return TRUE;
}

// explorer 生成的 WorkerW 在某些情况下是隐藏的（WS_VISIBLE 没置位），
// 挂在这个宿主下面的窗口会跟着一起不可见：视频在播但屏幕上什么都没有。
// 这一层本来就位于图标层(SHELLDLL_DefView)之下，让它显形不会挡住桌面图标。
static void EnsureHostVisible(HWND host)
{
    if (!host) return;

    wchar_t cls[64] = {};
    GetClassNameW(host, cls, 64);
    if (wcscmp(cls, L"WorkerW") != 0) return;      // 退化成 Progman 时别去动它

    if (!IsWindowVisible(host)) {
        ShowWindow(host, SW_SHOWNOACTIVATE);
        g_hostShownByUs = true;        // 记下来，退出时必须还原，否则会留一层黑底盖住桌面
        Log("wallpaper: host WorkerW was hidden -> shown (now vis=%d)", IsWindowVisible(host));
    }
}

// 上次进程被强行结束（任务管理器、崩溃）会留下"可见 + 空"的 WorkerW：
// 它盖在桌面壁纸之上、图标层之下，表现就是整个桌面全黑。
// 启动时先清一遍，把人从黑屏里救回来。
struct OrphanCtx { int n; };

static BOOL CALLBACK OrphanProc(HWND h, LPARAM lp)
{
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 64);
    if (wcscmp(cls, L"WorkerW") != 0) return TRUE;

    RECT r = {};
    if (!GetWindowRect(h, &r)) return TRUE;
    if (r.right - r.left < 800) return TRUE;      // 小尺寸 WorkerW 跟桌面无关
    if (!IsWindowVisible(h)) return TRUE;
    if (FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr)) return TRUE;  // 图标层，绝不能动
    if (FindWindowExW(h, nullptr, nullptr, nullptr)) return TRUE;              // 还有子窗，不是空壳

    ShowWindow(h, SW_HIDE);
    Log("wallpaper: hid orphan empty host %p", reinterpret_cast<void*>(h));
    ++reinterpret_cast<OrphanCtx*>(lp)->n;
    return TRUE;
}

static void HideOrphanLayers()
{
    OrphanCtx ctx = { 0 };
    EnumWindows(OrphanProc, reinterpret_cast<LPARAM>(&ctx));
    if (ctx.n > 0)
        Log("wallpaper: cleaned %d orphan layer(s) at startup", ctx.n);
}

static HWND FindWallpaperHost()
{
    HWND shellHost = nullptr;
    EnumWindows(FindDefViewProc, reinterpret_cast<LPARAM>(&shellHost));

    HWND host = nullptr;
    if (shellHost)
        host = FindWindowExW(nullptr, shellHost, L"WorkerW", nullptr);
    if (host) {
        EnsureHostVisible(host);
        return host;
    }

    HWND progman = FindWindowW(L"Progman", nullptr);
    if (progman) {
        DWORD_PTR res = 0;
        SendMessageTimeoutW(progman, 0x052C, 0, 0, SMTO_NORMAL, 1000, &res);
    }

    shellHost = nullptr;
    EnumWindows(FindDefViewProc, reinterpret_cast<LPARAM>(&shellHost));
    if (shellHost)
        host = FindWindowExW(nullptr, shellHost, L"WorkerW", nullptr);

    if (host) EnsureHostVisible(host);
    return host ? host : progman;
}

// 按"铺满且不变形"计算源裁切区域：视频比窗口宽就裁左右，反之裁上下
static void ApplyCrop(WallItem& it)
{
    if (!it.player) return;

    RECT rc = {};
    GetClientRect(it.hwnd, &rc);
    int ww = static_cast<int>(rc.right - rc.left);
    int wh = static_cast<int>(rc.bottom - rc.top);
    if (ww <= 0 || wh <= 0) return;

    SIZE vsz = {}, ar = {};
    if (SUCCEEDED(it.player->GetNativeVideoSize(&vsz, &ar)) && vsz.cx > 0 && vsz.cy > 0) {
        it.vw = vsz.cx;
        it.vh = vsz.cy;
    }
    if (it.vw <= 0 || it.vh <= 0) return;

    double targetAspect = static_cast<double>(ww) / wh;
    double videoAspect  = static_cast<double>(it.vw) / it.vh;

    MFVideoNormalizedRect src = { 0.0f, 0.0f, 1.0f, 1.0f };
    if (videoAspect > targetAspect) {
        float keep = static_cast<float>(targetAspect / videoAspect);
        src.left   = (1.0f - keep) / 2.0f;
        src.right  = 1.0f - src.left;
    } else if (videoAspect < targetAspect) {
        float keep = static_cast<float>(videoAspect / targetAspect);
        src.top    = (1.0f - keep) / 2.0f;
        src.bottom = 1.0f - src.top;
    }

    it.player->SetVideoSourceRect(&src);
    it.player->SetAspectRatioMode(MFVideoARMode_None);   // 拉伸到填满，靠上面的裁切避免变形
}

static LRESULT CALLBACK WallWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_ERASEBKGND: {
        RECT r = {};
        GetClientRect(hwnd, &r);
        HBRUSH b = CreateSolidBrush(RGB(0, 0, 0));
        FillRect(reinterpret_cast<HDC>(wp), &r, b);
        DeleteObject(b);
        return 1;
    }
    case WM_SIZE:
        for (int i = 0; i < g_wallN; ++i)
            if (g_wall[i].hwnd == hwnd) ApplyCrop(g_wall[i]);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static void StopWallpaper()
{
    g_wallCheckPending = false;
    // 只停"启动检查"定时器。巡检(timer 2)保留：失败之后还要靠它退避重试
    if (g_hwnd) KillTimer(g_hwnd, 1);

    for (int i = 0; i < g_wallN; ++i) {
        if (g_wall[i].player) {
            g_wall[i].player->Stop();
            g_wall[i].player->Shutdown();
            g_wall[i].player->Release();
            g_wall[i].player = nullptr;
        }
        if (g_wall[i].hwnd) {
            DestroyWindow(g_wall[i].hwnd);
            g_wall[i].hwnd = nullptr;
        }
        g_wall[i].ready  = false;
        g_wall[i].err    = S_OK;
        g_wall[i].posNs  = -1;
        g_wall[i].posTick = 0;
        g_wall[i].stuckN = 0;
    }
    g_wallN = 0;

    // 关键：把显形过的宿主藏回去。否则覆盖窗一销毁，这层空窗口就变成
    // 盖住桌面壁纸的黑色底板，用户看到的是"桌面全黑"。
    if (g_hostShownByUs && g_wallHost && IsWindow(g_wallHost)) {
        ShowWindow(g_wallHost, SW_HIDE);
        Log("wallpaper: host hidden back (vis=%d)", IsWindowVisible(g_wallHost));
        g_hostShownByUs = false;
    }
    g_wallHost = nullptr;
}

struct MonCtx { POINT origin; };

static BOOL CALLBACK MonCreateProc(HMONITOR hm, HDC, LPRECT, LPARAM lp)
{
    if (g_wallN >= 8) return FALSE;

    MonCtx* ctx = reinterpret_cast<MonCtx*>(lp);
    MONITORINFO mi = { sizeof(MONITORINFO) };
    if (!GetMonitorInfoW(hm, &mi)) return TRUE;

    RECT r = mi.rcMonitor;
    int x = static_cast<int>(r.left - ctx->origin.x);
    int y = static_cast<int>(r.top - ctx->origin.y);
    int w = static_cast<int>(r.right - r.left);
    int h = static_cast<int>(r.bottom - r.top);

    HWND wnd = CreateWindowExW(0, L"TaskbarTunerWall", L"",
                               WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
                               x, y, w, h, g_wallHost, nullptr,
                               GetModuleHandleW(nullptr), nullptr);
    if (!wnd) {
        Log("wallpaper: CreateWindow failed err=%lu", GetLastError());
        return TRUE;
    }

    g_wall[g_wallN].hwnd = wnd;
    g_wall[g_wallN].mon  = r;
    ++g_wallN;
    return TRUE;
}

struct MonList { RECT r[8]; int n; };

static BOOL CALLBACK MonListProc(HMONITOR hm, HDC, LPRECT, LPARAM lp)
{
    MonList* ml = reinterpret_cast<MonList*>(lp);
    if (ml->n >= 8) return FALSE;

    MONITORINFO mi = { sizeof(MONITORINFO) };
    if (!GetMonitorInfoW(hm, &mi)) return TRUE;
    ml->r[ml->n++] = mi.rcMonitor;
    return TRUE;
}

// 分辨率 / 刷新率变了（全屏独占程序进出、切显示模式都会触发）：屏数没变时
// 只把覆盖窗挪到新矩形再重算裁切，**不重开播放器**。
// 重开会把视频打回第 0 帧，用户看到的就是"一进出全屏，壁纸就从头开始"。
static bool RelayoutOverlays()
{
    if (g_wallN <= 0 || !g_wallHost || !IsWindow(g_wallHost)) return false;

    MonList ml = {};
    EnumDisplayMonitors(nullptr, nullptr, MonListProc, reinterpret_cast<LPARAM>(&ml));
    if (ml.n != g_wallN) return false;          // 加/减了屏幕，交给完整重建

    POINT origin = { 0, 0 };
    ClientToScreen(g_wallHost, &origin);

    for (int i = 0; i < g_wallN; ++i) {
        if (!g_wall[i].hwnd || !IsWindow(g_wall[i].hwnd)) return false;
        const RECT& r = ml.r[i];
        g_wall[i].mon = r;
        SetWindowPos(g_wall[i].hwnd, nullptr,
                     r.left - origin.x, r.top - origin.y,
                     r.right - r.left, r.bottom - r.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        ApplyCrop(g_wall[i]);
    }
    return true;
}

// 返回成功挂上播放器的屏幕数量
static int StartWallpaper(const std::wstring& path)
{
    StopWallpaper();
    g_wallLastHr = S_OK;
    g_wallRetryable = false;            // 除非下面的失败点重新标成"环境未就绪"
    // 先把巡检挂上：哪怕这次失败（开机早期宿主/播放器没就绪），下一轮还能重试
    if (g_hwnd) SetTimer(g_hwnd, 2, 2000, nullptr);
    if (path.empty()) return 0;

    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
        g_wallLastHr = HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
        Log("wallpaper: file not found");
        return 0;
    }

    // H.265 且系统没有解码器时，mfplay 会"假成功"（事件齐全但不出画面），
    // 所以必须在开播前先转成 H.264，不能等它报错。
    g_tcNoFfmpeg = false;
    std::wstring play = ResolvePlayable(path);
    if (play.empty()) {
        if (StartTranscode(path)) return 0;     // 转码线程跑完会再来一次
        g_wallLastHr = E_FAIL;
        Log("wallpaper: transcode refused (ffmpeg=%d)", g_tcNoFfmpeg ? 0 : 1);
        return 0;
    }

    if (!g_mfUp) {
        HRESULT hr = MFStartup(MF_VERSION, MFSTARTUP_LITE);
        if (FAILED(hr)) {
            g_wallLastHr = hr;
            Log("wallpaper: MFStartup hr=0x%08X", static_cast<unsigned>(hr));
            return 0;
        }
        g_mfUp = true;
    }

    g_wallHost = FindWallpaperHost();
    if (!g_wallHost) {
        g_wallLastHr = E_FAIL;
        g_wallRetryable = true;         // 桌面壳还没就绪，等巡检重试
        Log("wallpaper: no host window");
        return 0;
    }

    POINT hostOrigin = { 0, 0 };
    ClientToScreen(g_wallHost, &hostOrigin);

    MonCtx ctx = { hostOrigin };
    EnumDisplayMonitors(nullptr, nullptr, MonCreateProc, reinterpret_cast<LPARAM>(&ctx));
    if (g_wallN == 0) {
        g_wallRetryable = true;
        return 0;
    }

    // 兜底自检：宿主或覆盖窗口不可见就等于没放壁纸，强制显形
    {
        int visN = 0;
        for (int i = 0; i < g_wallN; ++i)
            if (IsWindowVisible(g_wall[i].hwnd)) ++visN;
        Log("wallpaper: host vis=%d  overlay visible %d/%d",
            IsWindowVisible(g_wallHost), visN, g_wallN);
        if (visN == 0) {
            EnsureHostVisible(g_wallHost);
            for (int i = 0; i < g_wallN; ++i)
                ShowWindow(g_wall[i].hwnd, SW_SHOWNOACTIVATE);
            for (int i = 0; i < g_wallN; ++i)
                if (IsWindowVisible(g_wall[i].hwnd)) ++visN;
            Log("wallpaper: forced show, now visible %d/%d", visN, g_wallN);
        }
    }

    int ok = 0;
    for (int i = 0; i < g_wallN; ++i) {
        WallItem& it = g_wall[i];
        it.ready = false;
        it.err   = S_OK;

        WpCallback* cb = new WpCallback();
        HRESULT hr = MFPCreateMediaPlayer(play.c_str(), FALSE, MFP_OPTION_NONE,
                                          cb, it.hwnd, &it.player);
        cb->Release();          // 播放器已持有引用

        if (FAILED(hr) || !it.player) {
            Log("wallpaper: MFPCreateMediaPlayer hr=0x%08X (screen %d)", static_cast<unsigned>(hr), i);
            it.err = hr;
            continue;
        }

        it.player->SetMute(TRUE);
        it.player->Play();
        ++ok;
    }

    // mfplay 打开失败是异步抛事件的，起个超时检查，别让坏文件"假装成功"
    if (ok == 0) {
        // 一块屏都没挂上：把刚建好的覆盖窗口销毁，否则桌面会留黑块
        g_wallRetryable = true;         // 播放器暂时创建不出来（设备/解码器未恢复），可重试
        StopWallpaper();
        return 0;
    }

    g_wallCheckPending = true;
    SetTimer(g_hwnd, 1, 4000, nullptr);
    SetTimer(g_hwnd, 2, 2000, nullptr);         // 保活巡检：谁停了就把谁拉起来
    return ok;
}

// 「有全屏程序在跑也不许停」的兜底。
// 正常情况播放器不会自己停；但全屏独占会让 DWM 暂停合成，mfplay 在设备丢失、
// 解码卡住、事件丢失时会把状态丢到 PAUSED/STOPPED 且不再自己回来，之后就一直是
// 一张静止的帧。这里每 2 秒巡一遍：状态不对就 Play()，真报错了才整套重启（限速）。
// 逐屏独立，所以主屏被全屏程序占着不影响副屏，反之亦然。
static void WallpaperKeepPlaying()
{
    DWORD now = GetTickCount();

    // 没有播放器：启动时环境还没就绪（explorer/GPU 没醒透），退避重试直到成功。
    // 这条兜住"休眠恢复≈冷启动"时，开机瞬间 StartWallpaper 失败后再没人拉起的空档。
    if (g_wallN <= 0) {
        if (g_wallPath.empty() || !g_wallRetryable) return;
        if (InterlockedCompareExchange(&g_tcBusy, 1, 1) == 1) return;
        DWORD wait = 4000u << (g_wallRetryN < 4 ? g_wallRetryN : 4);   // 4/8/16/32/60s
        if (wait > 60000u) wait = 60000u;
        if (g_wallRetryMs != 0 && now - g_wallRetryMs < wait) return;
        g_wallRetryMs = now;
        ++g_wallRetryN;
        Log("wallpaper: no player, retry #%d (next gap %u ms)", g_wallRetryN, wait);
        StartWallpaper(g_wallPath);
        return;
    }

    bool anyErr = false;
    for (int i = 0; i < g_wallN; ++i) {
        WallItem& it = g_wall[i];
        if (!it.player) continue;
        if (FAILED(it.err)) { anyErr = true; continue; }

        MFP_MEDIAPLAYER_STATE st = MFP_MEDIAPLAYER_STATE_EMPTY;
        if (FAILED(it.player->GetState(&st))) continue;
        if (st == MFP_MEDIAPLAYER_STATE_PLAYING) {
            // 假播放：状态是 PLAYING，但时间轴不再推进 —— 唤醒 / 设备丢失后解码停住
            // 而状态没变，画面就永远定格在那一帧。用播放位置是否推进来识破。
            if (!it.ready) continue;
            PROPVARIANT pv;
            PropVariantInit(&pv);
            LONGLONG pos = -1;
            if (SUCCEEDED(it.player->GetPosition(MFP_POSITIONTYPE_100NS, &pv)) && pv.vt == VT_I8)
                pos = pv.hVal.QuadPart;
            PropVariantClear(&pv);

            if (pos < 0 || pos != it.posNs) {    // 位置在走（或取不到位置），视为正常
                it.posNs   = pos;
                it.posTick = (pos >= 0) ? now : 0;
                it.stuckN  = 0;
                continue;
            }
            if (it.posTick == 0) { it.posTick = now; continue; }
            if (now - it.posTick < 5000) continue;

            if (it.stuckN == 0) {
                it.stuckN  = 1;
                it.posTick = now;
                it.player->Play();               // 先轻推一下
                Log("wallpaper: screen %d position frozen at %.1fs -> kick",
                    i, static_cast<double>(pos) / 10000000.0);
            } else {
                it.posTick = now;
                Log("wallpaper: screen %d still frozen at %.1fs -> restart",
                    i, static_cast<double>(pos) / 10000000.0);
                anyErr = true;                   // 走下面限速重启
            }
            continue;
        }
        if (st != MFP_MEDIAPLAYER_STATE_PAUSED &&
            st != MFP_MEDIAPLAYER_STATE_STOPPED) continue;   // 还在打开中，别打断

        if (st == MFP_MEDIAPLAYER_STATE_STOPPED) {
            PROPVARIANT pv = {};
            pv.vt = VT_I8;                  // 100ns，0 = 从头
            pv.hVal.QuadPart = 0;
            it.player->SetPosition(MFP_POSITIONTYPE_100NS, &pv);
        }
        it.player->Play();
        it.posNs   = -1;                    // 重新起播，位置重新采样
        it.posTick = 0;
        it.stuckN  = 0;
        Log("wallpaper: screen %d was %s -> resumed", i,
            st == MFP_MEDIAPLAYER_STATE_PAUSED ? "paused" : "stopped");
    }

    if (!anyErr) return;

    DWORD wait = (g_wallRestartN >= 3) ? 600000u : 60000u;   // 连错三次就冷却 10 分钟
    if (now - g_wallRestartMs < wait) return;
    if (g_wallRestartN >= 3) {
        Log("wallpaper: too many restarts, cooling down");
        g_wallRestartN = 0;
    }

    g_wallRestartMs = now;
    ++g_wallRestartN;
    Log("wallpaper: media error -> restart #%d", g_wallRestartN);
    if (!g_wallPath.empty()) StartWallpaper(g_wallPath);
}

// 唤醒/显示变更后的壁纸自检：只修真正坏掉的部分，能不动播放器就不动。
// 唤醒瞬间 GPU / 宿主可能还没恢复，无条件 Stop+Start 会把本来好好的播放器打死，
// 甚至卡在 Shutdown 里；所以这里先看窗口和宿主还在不在，其余交给巡检。
static void WallpaperHealthCheck(const char* why)
{
    if (g_wallPath.empty()) return;
    if (InterlockedCompareExchange(&g_tcBusy, 1, 1) == 1) {
        Log("%s: transcode busy, skip health check", why);
        return;
    }

    if (g_wallN <= 0 || !g_wallHost || !IsWindow(g_wallHost)) {
        Log("%s: no live player/host (n=%d) -> start", why, g_wallN);
        g_wallRetryN = 0; g_wallRetryMs = 0;
        StartWallpaper(g_wallPath);
        return;
    }

    bool dead = false;
    for (int i = 0; i < g_wallN; ++i) {
        if (!g_wall[i].hwnd || !IsWindow(g_wall[i].hwnd) || !g_wall[i].player) {
            dead = true;
            break;
        }
    }
    if (dead) {
        Log("%s: overlay window/player lost -> rebuild", why);
        g_wallRetryN = 0; g_wallRetryMs = 0;
        StartWallpaper(g_wallPath);
        return;
    }

    bool fixedVis = false;
    if (!IsWindowVisible(g_wallHost)) {
        EnsureHostVisible(g_wallHost);
        fixedVis = true;
    }
    for (int i = 0; i < g_wallN; ++i) {
        if (!IsWindowVisible(g_wall[i].hwnd)) {
            ShowWindow(g_wall[i].hwnd, SW_SHOWNOACTIVATE);
            fixedVis = true;
        }
    }
    Log("%s: players alive n=%d host_vis=%d (fixed vis=%d)",
        why, g_wallN, IsWindowVisible(g_wallHost), fixedVis ? 1 : 0);
}

static bool WallpaperAlive()
{
    for (int i = 0; i < g_wallN; ++i)
        if (g_wall[i].ready) return true;
    return false;
}

static HRESULT WallpaperErr()
{
    for (int i = 0; i < g_wallN; ++i)
        if (FAILED(g_wall[i].err)) return g_wall[i].err;
    return g_wallLastHr;
}

static const wchar_t* MfReason(HRESULT hr)
{
    switch (static_cast<unsigned>(hr)) {
    case 0xC00D36E5: return L"文件索引(moov)已损坏，读不出视频结构";
    case 0xC00D36C4: return L"容器格式不被支持，文件头可能被改写过";
    case 0xC00D36B4: return L"视频格式不被支持";
    case 0xC00D5212: return L"系统缺少该编码的解码器（H.265/HEVC 需先安装「HEVC 视频扩展」）";
    case 0x80070002: return L"找不到文件";
    }
    return L"未知原因";
}

// ------------------------------------------------------------------
// 文件体检：把"为什么放不了"说清楚（编码 / 容器 / 索引是否被改写）
// ------------------------------------------------------------------
struct VideoDiag {
    bool isHevc   = false;   // H.265
    bool isH264   = false;
    bool moovBad  = false;   // 找不到可用的 moov，索引缺失
    bool boxBad   = false;   // moov 内部盒子类型被非 ASCII 覆盖
    bool brandFps = false;   // 首个盒子类型被改写成 FPS\0
};

static bool ReadHeadTail(const std::wstring& path, std::string& head,
                         std::string& tail, unsigned long long& fsize)
{
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER li = {};
    GetFileSizeEx(h, &li);
    fsize = static_cast<unsigned long long>(li.QuadPart);

    const DWORD HEAD = 1u << 20, TAIL = 512u * 1024;
    DWORD want = static_cast<DWORD>(fsize < HEAD ? fsize : HEAD);
    head.resize(want);
    DWORD got = 0;
    ReadFile(h, &head[0], want, &got, nullptr);
    head.resize(got);

    tail.clear();
    if (fsize > HEAD) {
        unsigned long long tstart = fsize > TAIL ? fsize - TAIL : 0;
        LARGE_INTEGER pos; pos.QuadPart = static_cast<LONGLONG>(tstart);
        SetFilePointerEx(h, pos, nullptr, FILE_BEGIN);
        DWORD tlen = static_cast<DWORD>(fsize - tstart);
        tail.resize(tlen);
        got = 0;
        ReadFile(h, &tail[0], tlen, &got, nullptr);
        tail.resize(got);
    }
    CloseHandle(h);
    return true;
}

static bool TypeIsAscii(const char* p)
{
    for (int i = 0; i < 4; ++i) {
        unsigned char c = static_cast<unsigned char>(p[i]);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' || c == '-'))
            return false;
    }
    return true;
}

// 在缓冲里找出 moov，并校验它的子盒子；返回 true 表示结构可读
static bool CheckMoovTree(const std::string& buf, size_t& moovAt)
{
    size_t i = buf.find("moov");
    while (i != std::string::npos) {
        if (i >= 4) {
            const unsigned char* s = reinterpret_cast<const unsigned char*>(&buf[i - 4]);
            unsigned long sz = (unsigned long)s[0] << 24 | (unsigned long)s[1] << 16 |
                               (unsigned long)s[2] << 8 | (unsigned long)s[3];
            size_t bodyStart = i + 4;
            size_t bodyEnd = (i - 4) + sz;
            bool sizeFits = (sz >= 8) && (bodyEnd <= buf.size() + 8);
            if (sizeFits && bodyEnd <= buf.size()) {
                moovAt = i - 4;
                // 走一层子盒子，类型必须是 ASCII
                size_t off = bodyStart;
                while (off + 8 <= bodyEnd) {
                    const unsigned char* q = reinterpret_cast<const unsigned char*>(&buf[off]);
                    unsigned long csz = (unsigned long)q[0] << 24 | (unsigned long)q[1] << 16 |
                                        (unsigned long)q[2] << 8 | (unsigned long)q[3];
                    if (csz < 8 || off + csz > bodyEnd) return false;
                    if (!TypeIsAscii(&buf[off + 4])) return false;
                    off += csz;
                }
                return off == bodyEnd;
            }
        }
        i = buf.find("moov", i + 1);
    }
    return false;
}

static void DiagnoseVideoFile(const std::wstring& path, VideoDiag& d)
{
    std::string head, tail;
    unsigned long long fsize = 0;
    if (!ReadHeadTail(path, head, tail, fsize)) return;

    d.isHevc = head.find("hvc1") != std::string::npos || head.find("hev1") != std::string::npos ||
               tail.find("hvc1") != std::string::npos || tail.find("hev1") != std::string::npos;
    d.isH264 = head.find("avc1") != std::string::npos || tail.find("avc1") != std::string::npos;

    if (head.size() > 8 && head.compare(4, 4, std::string("FPS\0", 4)) == 0)
        d.brandFps = true;

    size_t at = 0;
    bool headOk = CheckMoovTree(head, at);
    bool tailOk = headOk ? true : CheckMoovTree(tail, at);
    bool found  = (head.find("moov") != std::string::npos) ||
                  (tail.find("moov") != std::string::npos);

    if (!found)       d.moovBad = true;
    else if (!headOk && !tailOk) { d.moovBad = true; d.boxBad = true; }
}

// 本机到底有没有 HEVC 解码器（不靠"文件类型"猜，直接问 Media Foundation）
static bool HasHevcDecoder()
{
    MFT_REGISTER_TYPE_INFO in = { MFMediaType_Video, MFVideoFormat_HEVC };
    IMFActivate** acts = nullptr;
    UINT32 n = 0;
    HRESULT hr = MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_ALL,
                           &in, nullptr, &acts, &n);
    if (SUCCEEDED(hr) && acts) {
        for (UINT32 i = 0; i < n; ++i) acts[i]->Release();
        CoTaskMemFree(acts);
    }
    return SUCCEEDED(hr) && n > 0;
}

// ------------------------------------------------------------------
// HEVC → H.264 转码缓存
// 依赖随包的 bin\ffmpeg.exe（LGPL）。转好的文件按"源路径+大小+修改时间"命名，
// 源文件不变就一直复用，不重复转。
// ------------------------------------------------------------------
static std::wstring ExeDir()
{
    wchar_t buf[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring s(buf);
    size_t p = s.find_last_of(L'\\');
    return (p == std::wstring::npos) ? std::wstring(L".") : s.substr(0, p);
}

static std::wstring FfmpegExe()
{
    const wchar_t* rel[] = { L"\\bin\\ffmpeg.exe", L"\\ffmpeg.exe" };
    for (int i = 0; i < 2; ++i) {
        std::wstring c = ExeDir() + rel[i];
        if (GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES) return c;
    }
    return L"ffmpeg.exe";        // 退回 PATH
}

// 轻量版不随包分发 ffmpeg，所以"找不到转码器"是正常状态而非故障，
// 提示语要停下来，不能反复尝试也别报成"文件坏了"。
static bool HasFfmpeg()
{
    const wchar_t* rel[] = { L"\\bin\\ffmpeg.exe", L"\\ffmpeg.exe" };
    for (int i = 0; i < 2; ++i) {
        std::wstring c = ExeDir() + rel[i];
        if (GetFileAttributesW(c.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    }
    wchar_t found[MAX_PATH] = L"";
    return SearchPathW(nullptr, L"ffmpeg.exe", nullptr, MAX_PATH, found, nullptr) > 0;
}

static std::wstring CacheDir()
{
    wchar_t base[MAX_PATH] = L"";
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH))
        wcscpy_s(base, MAX_PATH, L"C:\\Windows\\Temp");
    std::wstring d = std::wstring(base) + L"\\TaskbarTuner";
    CreateDirectoryW(d.c_str(), nullptr);
    d += L"\\cache";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

static std::wstring CachePathFor(const std::wstring& src)
{
    WIN32_FILE_ATTRIBUTE_DATA fad = {};
    unsigned long long size = 0, tm = 0;
    if (GetFileAttributesExW(src.c_str(), GetFileExInfoStandard, &fad)) {
        size = (static_cast<unsigned long long>(fad.nFileSizeHigh) << 32) | fad.nFileSizeLow;
        tm   = (static_cast<unsigned long long>(fad.ftLastWriteTime.dwHighDateTime) << 32) |
               fad.ftLastWriteTime.dwLowDateTime;
    }

    // 编码参数指纹：改了转码参数就把这里升级，旧缓存自动失效，不会拿旧的低画质文件顶替
    static const wchar_t* kEncProfile = L"amf-cqp20-v2";

    // FNV-1a：路径（不分大小写）+ 大小 + 修改时间 + 编码指纹
    unsigned long long h = 1469598103934665603ULL;
    for (size_t i = 0; i < src.size(); ++i) {
        wchar_t c = static_cast<wchar_t>(src[i] | 0x20);
        h ^= static_cast<unsigned long long>(c);
        h *= 1099511628211ULL;
    }
    h ^= size; h *= 1099511628211ULL;
    h ^= tm;   h *= 1099511628211ULL;
    for (size_t i = 0; kEncProfile[i]; ++i) {
        h ^= static_cast<unsigned long long>(kEncProfile[i]);
        h *= 1099511628211ULL;
    }

    wchar_t name[80];
    wsprintfW(name, L"%08X%08X_h264.mp4",
              static_cast<unsigned>(h >> 32), static_cast<unsigned>(h & 0xFFFFFFFF));
    return CacheDir() + L"\\" + name;
}

static bool RunFfmpeg(const std::wstring& cmdline, DWORD& code)
{
    std::wstring logPath = CacheDir() + L"\\ffmpeg_last.log";
    SECURITY_ATTRIBUTES sa = { sizeof(sa), nullptr, TRUE };
    HANDLE hLog = CreateFileW(logPath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);

    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    if (hLog != INVALID_HANDLE_VALUE) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdOutput = hLog;
        si.hStdError  = hLog;
    }

    PROCESS_INFORMATION pi = {};
    std::wstring cmd = cmdline;
    BOOL ok = CreateProcessW(nullptr, &cmd[0], nullptr, nullptr,
                             (hLog != INVALID_HANDLE_VALUE) ? TRUE : FALSE,
                             CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    if (hLog != INVALID_HANDLE_VALUE) CloseHandle(hLog);
    if (!ok) { code = GetLastError(); return false; }

    g_tcProc = pi.hProcess;
    WaitForSingleObject(pi.hProcess, INFINITE);
    g_tcProc = nullptr;

    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

static std::wstring ReadLogTail(const std::wstring& path, int maxChars)
{
    std::wstring out;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return out;

    std::string s;
    char buf[4096];
    size_t got = 0;
    while ((got = fread(buf, 1, sizeof(buf), f)) > 0) {
        s.append(buf, got);
        if (s.size() > 8192) s.erase(0, s.size() - 8192);    // 只留尾巴
    }
    fclose(f);
    if (s.empty()) return out;

    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    if (n > 0) {
        out.resize(n);
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), &out[0], n);
    }
    if (static_cast<int>(out.size()) > maxChars)
        out = out.substr(out.size() - maxChars);
    return out;
}

// 依次尝试：AMD 硬编 → Media Foundation 编码器 → 软件编码（openh264）
static bool TranscodeToH264(const std::wstring& src, const std::wstring& dst)
{
    // 画质优先：CQP 18/20/22（实测同等体积下，VMAF 比定码率方案高 0.4~2 分，最差帧也更稳）
    // 桌面壁纸是静止画面为主的内容，CQP 会按复杂度分配码率，比 12M 定码率更划算
    const wchar_t* tries[] = {
        L"-c:v h264_amf -rc cqp -qp_i 20 -qp_p 22 -qp_b 24",
        L"-c:v h264_mf -b:v 20M",
        L"-c:v libopenh264 -b:v 10M",
    };
    std::wstring ff = FfmpegExe();

    for (int i = 0; i < 3; ++i) {
        DeleteFileW(dst.c_str());
        std::wstring cmd = L"\"" + ff + L"\" -hide_banner -nostdin -y -loglevel error -i \"" +
                           src + L"\" -map 0:v:0 -an -vf \"scale=trunc(iw/2)*2:trunc(ih/2)*2\" " +
                           tries[i] + L" -movflags +faststart \"" + dst + L"\"";
        DWORD code = 1;
        if (RunFfmpeg(cmd, code) && code == 0) {
            WIN32_FILE_ATTRIBUTE_DATA fad = {};
            if (GetFileAttributesExW(dst.c_str(), GetFileExInfoStandard, &fad) &&
                (fad.nFileSizeHigh || fad.nFileSizeLow > 4096)) {
                Log("transcode: attempt %d ok", i);
                return true;
            }
        }
        Log("transcode: attempt %d failed code=%lu", i, code);
    }
    return false;
}

static DWORD WINAPI TranscodeThreadProc(LPVOID)
{
    bool ok = TranscodeToH264(g_tcSrc, g_tcDst);
    PostMessageW(g_hwnd, WM_WP_TRANSCODE, ok ? 1 : 0, 0);
    return 0;
}

// 返回可以直接交给 mfplay 的路径：原文件 / 已转好的缓存 / 空（需要转码）
static std::wstring ResolvePlayable(const std::wstring& src)
{
    VideoDiag d;
    DiagnoseVideoFile(src, d);
    if (!d.isHevc)        return src;      // 非 H.265，交给 MF
    if (HasHevcDecoder()) return src;      // 装了扩展就不用折腾

    std::wstring cache = CachePathFor(src);
    if (GetFileAttributesW(cache.c_str()) != INVALID_FILE_ATTRIBUTES) {
        Log("transcode: cache hit");
        return cache;
    }
    return L"";
}

static bool StartTranscode(const std::wstring& src)
{
    if (InterlockedCompareExchange(&g_tcBusy, 1, 0) != 0) return false;

    if (!HasFfmpeg()) {
        InterlockedExchange(&g_tcBusy, 0);
        g_tcNoFfmpeg = true;
        Log("transcode: ffmpeg missing (lite build)");
        return false;
    }

    g_tcSrc = src;
    g_tcDst = CachePathFor(src);
    g_tcUserPicked = false;
    g_tcThread = CreateThread(nullptr, 0, TranscodeThreadProc, nullptr, 0, nullptr);
    if (!g_tcThread) {
        InterlockedExchange(&g_tcBusy, 0);
        return false;
    }
    Log("transcode: start");
    Balloon(L"正在准备视频", L"这是 H.265 视频，需要先转成 H.264，请稍等……");
    return true;
}

static void KillTranscode()
{
    if (g_tcProc) {
        TerminateProcess(g_tcProc, 1);
        WaitForSingleObject(g_tcProc, 2000);
        g_tcProc = nullptr;
    }
}

static void TranscodeFailBox()
{
    std::wstring log = ReadLogTail(CacheDir() + L"\\ffmpeg_last.log", 400);
    if (log.empty()) log = L"（没有输出）";

    std::wstring msg = L"这个 H.265 视频没法播放。\n\n"
                       L"本机没有 HEVC 解码器，程序已尝试用 ffmpeg 转成 H.264，但失败了。\n"
                       L"若这份文件来自壁纸客户端（如飞火），它的索引和媒体数据是加密的私有封装，\n"
                       L"转码器也无从下手——这是设计如此，不是文件损坏。\n\n"
                       L"转码器输出：\n" + log;
    MessageBoxW(g_hwnd, msg.c_str(), L"动态壁纸", MB_ICONWARNING | MB_OK);
}

// 轻量版：能识别出 H.265、也确实没有系统解码器，但本版没带转码器。
// 这不是故障，别用"转码失败"的语气吓人，直接讲清楚怎么办。
static void NoTranscoderBox()
{
    std::wstring msg = L"这个视频是 H.265 (HEVC) 编码，本机没有 HEVC 解码器，需要先转成 H.264。\n\n"
                       L"当前使用的是轻量版，未内置转码组件（ffmpeg），因此无法自动转换。\n"
                       L"程序本身工作正常，播放普通的 H.264 视频不受影响。\n\n"
                       L"想让它支持 H.265，把 ffmpeg.exe 放进这个位置即可（无需重装）：\n"
                       L"  " + ExeDir() + L"\\bin\\ffmpeg.exe\n\n"
                       L"如果这份文件来自壁纸客户端（如飞火），即使放了 ffmpeg 也播不了——\n"
                       L"它的索引和媒体数据是加密的私有封装，只能用它自家的客户端播放。";
    MessageBoxW(g_hwnd, msg.c_str(), L"动态壁纸", MB_ICONINFORMATION | MB_OK);
}

static void WallpaperFailBox(HRESULT hr, const std::wstring& path)
{
    VideoDiag d;
    if (!path.empty()) DiagnoseVideoFile(path, d);

    const wchar_t* enc = d.isHevc ? L"H.265 (HEVC)" : (d.isH264 ? L"H.264 (AVC)" : L"识别不出");

    std::wstring ctr;
    if (d.boxBad)      ctr = L"索引区数值不可读（盒子结构能认出来，表里数据是密文）";
    else if (d.moovBad) ctr = L"找不到索引区(moov)，文件结构不完整";
    else                ctr = L"索引区可读";

    std::wstring advice;
    if (d.boxBad) {
        advice += L"· 这是壁纸客户端（如飞火）的私有封装：盒子名是明文，但索引表和媒体数据被加密，\n"
                  L"  只有它自家的播放器解得开。ffmpeg、PotPlayer、本程序拿到的都是密文，不是文件坏了。\n"
                  L"  想要画面只能用它自己的客户端播放（或录屏），重新下载也不会变。\n";
    }
    else if (d.moovBad) {
        advice += L"· 这份文件缺少索引区：帧边界信息丢失，视频数据还在但没人定位得了。\n"
                  L"  ffmpeg 和 PotPlayer 同样读不了，只能换一个正常的文件。\n";
    }
    if (d.isHevc && !HasHevcDecoder()) {
        if (HasFfmpeg()) {
            advice += L"· 本机没有 HEVC 解码器，程序会自动把 H.265 转成 H.264 再播；\n"
                      L"  能走到这一步说明转码也失败了，问题在文件本身。\n";
        } else {
            advice += L"· 本机没有 HEVC 解码器，且当前轻量版未内置转码组件（ffmpeg）。\n"
                      L"  把 ffmpeg.exe 放到 bin 目录后可以再试。\n";
        }
    }
    if (advice.empty()) {
        advice = L"· 建议换用普通的 H.264 编码 mp4。\n";
    }

    wchar_t body[1200];
    wsprintfW(body,
              L"这个视频没法播放。\n\n"
              L"编码：%s\n容器：%s\n错误：0x%08X —— %s\n\n%s",
              enc, ctr.c_str(), static_cast<unsigned>(hr), MfReason(hr), advice.c_str());
    MessageBoxW(g_hwnd, body, L"动态壁纸", MB_ICONWARNING | MB_OK);
}

static void WallpaperGiveUp(HRESULT hr)
{
    Log("wallpaper: give up hr=0x%08X", static_cast<unsigned>(hr));
    std::wstring bad = g_wallPath;
    StopWallpaper();
    g_wallPath.clear();
    SaveConfig();
    WallpaperFailBox(hr, bad);
}

static bool PickVideoFile(std::wstring& out)
{
    wchar_t buf[MAX_PATH * 2] = {};
    if (!g_wallPath.empty())
        lstrcpynW(buf, g_wallPath.c_str(), ARRAYSIZE(buf));

    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = g_hwnd;
    ofn.lpstrFilter = L"视频文件\0*.mp4;*.m4v;*.mov;*.wmv;*.avi;*.mkv\0所有文件\0*.*\0";
    ofn.lpstrFile   = buf;
    ofn.nMaxFile    = ARRAYSIZE(buf);
    ofn.lpstrTitle  = L"选择动态壁纸视频";
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (!GetOpenFileNameW(&ofn)) return false;
    out = buf;
    return true;
}

// ------------------------------------------------------------------
// 居中：UI Automation 测量 + SetWindowPos 平移
// ------------------------------------------------------------------
static bool InitUIA()
{
    HRESULT hr = CoCreateInstance(__uuidof(CUIAutomation), nullptr,
                                  CLSCTX_INPROC_SERVER,
                                  __uuidof(IUIAutomation),
                                  reinterpret_cast<void**>(&g_uia));
    if (FAILED(hr) || !g_uia) return false;

    hr = g_uia->get_ControlViewWalker(&g_walker);
    if (FAILED(hr)) return false;
    return g_walker != nullptr;
}

static IUIAutomationElement* FindTaskListElement(HWND trayWnd)
{
    if (!g_uia) return nullptr;

    IUIAutomationElement* tray = nullptr;
    if (FAILED(g_uia->ElementFromHandle(trayWnd, &tray)) || !tray)
        return nullptr;

    VARIANT v;
    VariantInit(&v);
    v.vt      = VT_BSTR;
    v.bstrVal = SysAllocString(L"MSTaskListWClass");

    IUIAutomationCondition* cond = nullptr;
    g_uia->CreatePropertyCondition(UIA_ClassNamePropertyId, v, &cond);
    VariantClear(&v);

    IUIAutomationElement* list = nullptr;
    if (cond) {
        tray->FindFirst(TreeScope_Descendants, cond, &list);
        cond->Release();
    }
    tray->Release();
    return list;
}

static HWND ElementHwnd(IUIAutomationElement* e)
{
    UIA_HWND h = 0;
    if (FAILED(e->get_CurrentNativeWindowHandle(&h)))
        return nullptr;
    return reinterpret_cast<HWND>(h);
}

// 枚举所有任务栏：主屏 Shell_TrayWnd + 每个副屏各一个 Shell_SecondaryTrayWnd
// 注意两者层级不同：
//   主屏  Shell_TrayWnd > ReBarWindow32  > MSTaskSwWClass > MSTaskListWClass
//   副屏  Shell_SecondaryTrayWnd > WorkerW > MSTaskListWClass
static int EnumTrayWnds(HWND* out, int maxN)
{
    struct Ctx { HWND* p; int n; int max; } ctx = { out, 0, maxN };

    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        Ctx* c = reinterpret_cast<Ctx*>(lp);
        if (c->n >= c->max) return FALSE;
        wchar_t cls[64] = {};
        GetClassNameW(h, cls, 64);
        if (wcscmp(cls, L"Shell_TrayWnd") == 0 ||
            wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
            c->p[c->n++] = h;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    return ctx.n;
}

// 把列表窗口在父客户区内水平平移 dx 像素
// 用增量而非绝对坐标，这样与图标在窗口内的起始留白无关，主副屏都适用
static void MoveListBy(HWND listHwnd, int dx)
{
    if (dx == 0) return;

    HWND parent = GetParent(listHwnd);
    if (!parent) return;

    RECT cur = {};
    GetWindowRect(listHwnd, &cur);

    POINT origin = { 0, 0 };
    ClientToScreen(parent, &origin);

    int newX = static_cast<int>(cur.left - origin.x) + dx;
    if (newX < 0) newX = 0;   // 副屏坐标是负的，这里比较的是相对父窗口的偏移

    SetWindowPos(listHwnd, nullptr, newX, static_cast<int>(cur.top - origin.y), 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
}

// ------------------------------------------------------------------
// 透明丢失自愈
//
// Windows 会在几种情况下悄悄把任务栏的 accent（透明）丢掉：全屏程序进出、
// 锁屏解锁、睡眠唤醒、UAC 安全桌面、主题或个性化设置变化。丢掉之后
// Shell_TrayWnd 退回主题纯色（深色主题下就是一块黑），而副屏往往还留着透明，
// 于是出现"一黑一透明"。
//
// 没法回读状态：GetWindowCompositionAttribute 对任务栏窗口直接返回 FALSE（实测）。
// 也不能拿"任务栏上方"当参照 —— 有窗口最大化时，上方是窗口内容，不是被任务栏
// 挡住的那层壁纸，比亮度会得出错误结论（实测踩过）。
//
// 所以只看任务栏自己：透明时栏内横向跟着壁纸起伏，纯色时是一条直线。
// 实测标定（1920 宽任务栏，同一段空白背景）：
//   正常透明 63~66 / 模糊态(state=3) 24~26 / 纯色(state=0) 0.00
// 判据不取"最不平"的窗口（图标本身就有纹理，会把纯色栏掩护过去），
// 而是数"有几个窗口死平"：纯色栏的空隙恒定为 0，透明栏每个窗口都有起伏。
// ------------------------------------------------------------------
static bool BarLooksSolid(HWND tray)
{
    RECT r = {};
    if (!GetWindowRect(tray, &r)) return false;
    const int w = r.right - r.left, h = r.bottom - r.top;
    if (w < 240 || h < 16) return false;

    // 关键：一次 BitBlt 把整条栏抓进内存再算。
    // 千万别用逐点 GetPixel —— DWM 合成下每次调用都会触发一次读回，
    // 几百次就要好几秒（实测把循环周期拖到 17 秒）。
    HDC screen = GetDC(nullptr);
    if (!screen) return false;
    HDC     mem  = CreateCompatibleDC(screen);
    HBITMAP bmp  = CreateCompatibleBitmap(screen, w, h);
    HGDIOBJ old  = SelectObject(mem, bmp);
    BitBlt(mem, 0, 0, w, h, screen, r.left, r.top, SRCCOPY);

    BITMAPINFO bi = {};
    bi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth       = w;
    bi.bmiHeader.biHeight      = -h;        // 负值 = 自上而下
    bi.bmiHeader.biPlanes      = 1;
    bi.bmiHeader.biBitCount    = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    std::vector<BYTE> buf(static_cast<size_t>(w) * h * 4);
    int got = GetDIBits(mem, bmp, 0, h, buf.data(), &bi, DIB_RGB_COLORS);

    SelectObject(mem, old);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    if (got == 0) return false;

    auto lum = [&](int x, int y) -> double {
        const BYTE* p = &buf[(static_cast<size_t>(y) * w + x) * 4];
        return 0.299 * p[2] + 0.587 * p[1] + 0.114 * p[0];   // 内存里是 BGRA
    };

    // 在整条栏上均匀撒 12 个窗口，逐个算横向标准差。
    // 判据只用"有几个窗口完全平坦"：纯色任务栏的空隙是精确恒定的（实测 0.00），
    // 而覆盖到图标、托盘时钟的那几个窗口标准差很高 —— 窗口多撒一些，
    // 保证纯色栏总有 >=4 个落在空隙里（图标只占中间一段，托盘在右端）。
    const int winN = 12, winW = 60;
    int flat = 0, valid = 0;

    for (int i = 0; i < winN; ++i) {
        int x0 = 40 + (w - 80 - winW) * i / (winN - 1);
        const int ys[2] = { h / 3, (h * 2) / 3 };

        double localMax = 0;
        bool   okLine   = false;
        for (int k = 0; k < 2; ++k) {
            if (ys[k] < 0 || ys[k] >= h) continue;
            int    n = 0;
            double sum = 0, sum2 = 0;
            for (int x = x0; x <= x0 + winW; x += 2) {
                if (x < 0 || x >= w) continue;
                double l = lum(x, ys[k]);
                sum += l; sum2 += l * l; ++n;
            }
            if (n < 20) continue;
            double m = sum / n, v = sum2 / n - m * m;
            if (v < 0) v = 0;
            double s = std::sqrt(v);
            if (s > localMax) localMax = s;
            okLine = true;
        }
        if (!okLine) continue;
        ++valid;
        if (localMax < 2.0) ++flat;
    }

    if (valid < 8) return false;
    return flat >= 4;
}

// 透明兜底看门狗。
//
// 先说清机制：任务栏的亚克力/透明由 explorer 自己维护，它在若干时机
// （解锁、任务栏重新显示、省电模式关掉透明效果、个别全屏程序进出）会用自己的
// 状态重新合成任务栏，把第三方贴上去的 accent 直接抹掉。没有任何公开 API
// 能阻止它，社区同类工具（TranslucentTB 等）也都是"事件点重贴"。
//
// 所以真正的修法是：把已知事件点全部接上，事件点重贴（瞬时、零开销），
// 这里只留一条低频兜底，应付没有消息可听的未知时机。
// 实测这条兜底几乎不吃 CPU（15 秒内 1.58s vs 1.56s，测不出来）。
static DWORD WINAPI AccentWatchProc(LPVOID)
{
    while (InterlockedCompareExchange(&g_running, 1, 1) == 1) {
        // 唤醒/显示切换/解锁后的几秒里 DWM 还没恢复，抓屏可能是黑帧，判了也是误判
        if (GetTickCount() < g_watchQuietUntil) { Sleep(300); continue; }
        if (g_cfg.mode != 0 && g_cfg.mode != 4 &&
            GetTickCount() - g_lastReapplyMs > 1500) {
            HWND trays[16] = {};
            int  n = EnumTrayWnds(trays, 16);
            for (int i = 0; i < n; ++i) {
                if (BarLooksSolid(trays[i])) {
                    // 记下当时的前台窗口，下次真出问题能直接看出是谁干的
                    wchar_t fg[256] = {};
                    HWND f = GetForegroundWindow();
                    if (f) GetWindowTextW(f, fg, 256);
                    Log("accent lost on tray#%d (foreground=\"%ls\") -> reapplied",
                        i, fg[0] ? fg : L"-");
                    ApplyAccent(trays[i], g_curState, g_curColor);
                    g_lastReapplyMs = GetTickCount();
                    Sleep(400);         // 等 DWM 重绘，别连环触发
                    break;
                }
            }
        }
        Sleep(1200);
    }
    return 0;
}

// 对单个任务栏做一次居中；tag 仅用于日志区分主/副屏
static bool CenterOne(HWND trayWnd, const wchar_t* tag)
{
    IUIAutomationElement* list = FindTaskListElement(trayWnd);
    if (!list) {
        Log("[%ls] UIA: MSTaskListWClass not found", tag);
        return false;
    }

    IUIAutomationElement* first = nullptr;
    IUIAutomationElement* last  = nullptr;
    g_walker->GetFirstChildElement(list, &first);
    g_walker->GetLastChildElement(list, &last);

    HWND listHwnd = ElementHwnd(list);
    bool ok = false;

    if (first && last && listHwnd) {
        RECT fr = {}, lr = {}, trayR = {};
        bool okF = SUCCEEDED(first->get_CurrentBoundingRectangle(&fr));
        bool okL = SUCCEEDED(last->get_CurrentBoundingRectangle(&lr));
        GetWindowRect(trayWnd, &trayR);

        if (okF && okL) {
            // 最后一个子元素若是空占位块（宽度为 0），用它的 left 当右边界；
            // 若是真实按钮，必须用 right，否则会少算一个按钮的宽度
            int rightEdge = (lr.right > lr.left) ? static_cast<int>(lr.right)
                                                 : static_cast<int>(lr.left);
            int size = rightEdge - static_cast<int>(fr.left);
            int barW = static_cast<int>(trayR.right - trayR.left);

            if (size > 0 && barW > 0) {
                int curCenter = (static_cast<int>(fr.left) + rightEdge) / 2;
                int tgtCenter = static_cast<int>(trayR.left) + barW / 2;
                int dx        = tgtCenter - curCenter;

                if (dx > 1 || dx < -1)   // 1px 内不折腾，避免抖动
                    MoveListBy(listHwnd, dx);

                Log("[%ls] size=%d bar=%d cur=%d tgt=%d dx=%d hwnd=%p",
                    tag, size, barW, curCenter, tgtCenter, dx, (void*)listHwnd);
                ok = true;
            }
        }
    } else {
        Log("[%ls] UIA: first/last child missing", tag);
    }

    if (first) first->Release();
    if (last)  last->Release();
    list->Release();
    return ok;
}

// 遍历主屏 + 所有副屏任务栏
static int CenterAll()
{
    HWND trays[16] = {};
    int  n = EnumTrayWnds(trays, 16);
    int  done = 0;

    for (int i = 0; i < n; ++i) {
        wchar_t cls[64] = {};
        GetClassNameW(trays[i], cls, 64);
        bool primary = (wcscmp(cls, L"Shell_TrayWnd") == 0);
        wchar_t tag[32];
        wsprintfW(tag, primary ? L"main" : L"mon%d", i);
        if (CenterOne(trays[i], tag)) ++done;
    }
    return done;
}

static void CenterOnce()
{
    CenterAll();
}


// 调试用：枚举某个任务栏上所有按钮元素及其位置
static void DumpChildrenOf(HWND trayWnd, const wchar_t* tag)
{
    if (!g_verbose) return;

    IUIAutomationElement* list = FindTaskListElement(trayWnd);
    if (!list) {
        Log("[%ls] dump: no list", tag);
        return;
    }

    char buf[1200] = {};
    int  n = 0;
    int  idx = 0;

    IUIAutomationElement* c = nullptr;
    g_walker->GetFirstChildElement(list, &c);
    while (c && idx < 12) {
        RECT r = {};
        c->get_CurrentBoundingRectangle(&r);
        n += sprintf_s(buf + n, sizeof(buf) - n, "[%d]%d-%d ", idx,
                       static_cast<int>(r.left), static_cast<int>(r.right));
        if (n > 1000) break;

        IUIAutomationElement* next = nullptr;
        g_walker->GetNextSiblingElement(c, &next);
        c->Release();
        c = next;
        ++idx;
    }
    if (c) c->Release();
    list->Release();

    Log("[%ls] children=%d  %s", tag, idx, buf);
}

static void DumpChildren()
{
    if (!g_verbose) return;

    HWND trays[16] = {};
    int  n = EnumTrayWnds(trays, 16);
    for (int i = 0; i < n; ++i) {
        wchar_t cls[64] = {};
        GetClassNameW(trays[i], cls, 64);
        wchar_t tag[32];
        wsprintfW(tag, (wcscmp(cls, L"Shell_TrayWnd") == 0) ? L"main" : L"mon%d", i);
        DumpChildrenOf(trays[i], tag);
    }
}

static void ResetOne(HWND trayWnd)
{
    IUIAutomationElement* list = FindTaskListElement(trayWnd);
    if (!list) return;

    HWND listHwnd = ElementHwnd(list);
    if (listHwnd) {
        HWND parent = GetParent(listHwnd);
        if (parent) {
            RECT cur = {};
            GetWindowRect(listHwnd, &cur);
            POINT origin = { 0, 0 };
            ClientToScreen(parent, &origin);
            MoveListBy(listHwnd, static_cast<int>(origin.x) - static_cast<int>(cur.left));
        }
    }
    list->Release();
}

static void ResetCenter()
{
    HWND trays[16] = {};
    int  n = EnumTrayWnds(trays, 16);
    for (int i = 0; i < n; ++i)
        ResetOne(trays[i]);
}

static DWORD WINAPI CenterThreadProc(LPVOID)
{
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) return 0;

    if (!InitUIA()) {
        Log("UIA init failed");
        CoUninitialize();
        return 0;
    }

    bool wasCentered = true;
    bool dumped = false;
    while (InterlockedCompareExchange(&g_running, 1, 1) == 1) {
        // 唤醒后先让 explorer 缓一缓：UIA 跨进程调用在它忙的时候会卡很久
        if (GetTickCount() < g_uiQuietUntil) { Sleep(150); continue; }
        if (g_cfg.center) {
            if (!dumped) {
                // 先归位，观察未被裁剪时的真实图标分布
                ResetCenter();
                Sleep(250);
                DumpChildren();
                dumped = true;
            }
            CenterOnce();
            wasCentered = true;
        } else if (wasCentered) {
            ResetCenter();
            wasCentered = false;
        }
        Sleep(700);
    }

    // 退出前把任务栏图标位置还原，避免留下居中残迹
    if (wasCentered)
        ResetCenter();

    if (g_walker) { g_walker->Release(); g_walker = nullptr; }
    if (g_uia)    { g_uia->Release();    g_uia = nullptr; }
    CoUninitialize();
    return 0;
}

// ------------------------------------------------------------------
// 托盘
// ------------------------------------------------------------------
// 按目标像素尺寸取图标：ico 内含 16/20/24/32/40/48/64/96/128/256 十档，
// LoadImage 会挑最接近的一档，Per-monitor DPI 下托盘就是 16/20/24/32 这几档。
// 资源缺失时回退系统默认图标，绝不让托盘变成空白格。
static HICON LoadAppIcon(int cx, int cy)
{
    HMODULE mod = GetModuleHandleW(nullptr);

    HICON h = reinterpret_cast<HICON>(LoadImageW(
        mod, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR));

    if (!h)
        h = reinterpret_cast<HICON>(LoadImageW(
            mod, MAKEINTRESOURCEW(IDI_APPICON), IMAGE_ICON, 0, 0,
            LR_DEFAULTSIZE | LR_DEFAULTCOLOR));

    if (!h)
        h = LoadIconW(nullptr, IDI_APPLICATION);

    return h;
}

static void AddTrayIcon()
{
    g_nid.cbSize           = sizeof(g_nid);
    g_nid.hWnd             = g_hwnd;
    g_nid.uID              = 1;
    g_nid.uFlags           = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAYICON;
    g_nid.hIcon            = LoadAppIcon(GetSystemMetrics(SM_CXSMICON),
                                         GetSystemMetrics(SM_CYSMICON));
    lstrcpynW(g_nid.szTip, L"TaskbarTuner", ARRAYSIZE(g_nid.szTip));

    Shell_NotifyIconW(g_trayAdded ? NIM_MODIFY : NIM_ADD, &g_nid);
    g_trayAdded = true;
}

static void Balloon(const wchar_t* title, const wchar_t* text)
{
    if (!g_trayAdded) return;
    NOTIFYICONDATAW nid = g_nid;
    nid.uFlags      = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    lstrcpynW(nid.szInfoTitle, title, ARRAYSIZE(nid.szInfoTitle));
    lstrcpynW(nid.szInfo, text, ARRAYSIZE(nid.szInfo));
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void ShowMenu()
{
    const wchar_t* names[] = {
        L"正常（系统默认）", L"透明", L"模糊", L"亚克力", L"不透明"
    };

    HMENU sub = CreatePopupMenu();
    for (int i = 0; i < 5; ++i) {
        UINT flags = MF_STRING;
        if (g_cfg.mode == i) flags |= MF_CHECKED;
        AppendMenuW(sub, flags, IDM_MODE_BASE + i, names[i]);
    }

    HMENU wall = CreatePopupMenu();
    AppendMenuW(wall, MF_STRING, IDM_WP_PICK, L"选择视频文件…");
    AppendMenuW(wall, MF_STRING | (g_wallPath.empty() ? MF_GRAYED : 0), IDM_WP_STOP,
                L"停止动态壁纸");
    if (!g_wallPath.empty()) {
        const wchar_t* name = wcsrchr(g_wallPath.c_str(), L'\\');
        name = name ? name + 1 : g_wallPath.c_str();
        wchar_t item[128];
        lstrcpynW(item, name, ARRAYSIZE(item));
        AppendMenuW(wall, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(wall, MF_STRING | MF_GRAYED, 0, item);
    }

    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), L"任务栏外观");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(wall), L"动态壁纸");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (g_cfg.center ? MF_CHECKED : 0), IDM_CENTER, L"图标居中");
    AppendMenuW(menu, MF_STRING | (g_cfg.autostart ? MF_CHECKED : 0), IDM_AUTOSTART, L"开机自启");
    AppendMenuW(menu, MF_STRING, IDM_REFRESH, L"立即重排");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出");

    POINT pt = {};
    GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

// ------------------------------------------------------------------
// 窗口过程
// ------------------------------------------------------------------
static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_TRAYICON: {
        UINT evt = LOWORD(lParam);
        if (evt == WM_RBUTTONUP || evt == WM_CONTEXTMENU)
            ShowMenu();
        else if (evt == WM_LBUTTONDBLCLK) {
            g_cfg.center = g_cfg.center ? 0 : 1;
            SaveConfig();
        }
        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id >= IDM_MODE_BASE && id < IDM_MODE_BASE + 5) {
            g_cfg.mode = id - IDM_MODE_BASE;
            SaveConfig();
            ApplyAppearance();
        } else if (id == IDM_CENTER) {
            g_cfg.center = g_cfg.center ? 0 : 1;
            SaveConfig();
        } else if (id == IDM_AUTOSTART) {
            g_cfg.autostart = g_cfg.autostart ? 0 : 1;
            SaveConfig();
            SetAutostart(g_cfg.autostart != 0);
        } else if (id == IDM_REFRESH) {
            ApplyAppearance();
        } else if (id == IDM_WP_PICK) {
            std::wstring picked;
            if (PickVideoFile(picked)) {
                int n = StartWallpaper(picked);
                if (n > 0) {
                    g_wallPath = picked;
                    SaveConfig();
                } else if (InterlockedCompareExchange(&g_tcBusy, 1, 1) == 1) {
                    // 正在转码：先记住选择，转完由 WM_WP_TRANSCODE 接手播放
                    g_wallPath = picked;
                    g_tcUserPicked = true;
                    SaveConfig();
                } else {
                    HRESULT hr = WallpaperErr();
                    bool noTc = g_tcNoFfmpeg;
                    StopWallpaper();
                    g_wallPath.clear();
                    SaveConfig();
                    if (noTc) NoTranscoderBox();
                    else      WallpaperFailBox(hr, picked);
                }
            }
        } else if (id == IDM_WP_STOP) {
            StopWallpaper();
            g_wallPath.clear();
            SaveConfig();
        } else if (id == IDM_EXIT) {
            DestroyWindow(hwnd);
        }
        return 0;
    }

    case WM_WP_READY: {
        IMFPMediaPlayer* p = reinterpret_cast<IMFPMediaPlayer*>(wParam);
        for (int i = 0; i < g_wallN; ++i) {
            if (g_wall[i].player && g_wall[i].player == p) {
                g_wall[i].ready = true;
                g_wall[i].err   = S_OK;
                ApplyCrop(g_wall[i]);
                Log("wallpaper: ready screen %d video %ldx%ld", i, g_wall[i].vw, g_wall[i].vh);
                break;
            }
        }

        bool allReady = (g_wallN > 0);
        for (int i = 0; i < g_wallN; ++i)
            if (!g_wall[i].ready) allReady = false;

        if (allReady) {
            g_wallCheckPending = false;
            g_wallRestartN = 0;             // 播起来了就重置重启计数
            g_wallRetryN = 0;
            g_wallRetryMs = 0;
            KillTimer(hwnd, 1);
        }
        return 0;
    }

    case WM_WP_TRANSCODE: {
        bool ok = (wParam != 0);
        if (g_tcThread) { CloseHandle(g_tcThread); g_tcThread = nullptr; }
        InterlockedExchange(&g_tcBusy, 0);
        Log("transcode: finished ok=%d", ok ? 1 : 0);

        if (ok) {
            StartWallpaper(g_tcDst);        // 直接播转好的缓存
        } else {
            KillTranscode();
            StopWallpaper();
            g_wallPath.clear();
            SaveConfig();
            if (g_tcUserPicked) TranscodeFailBox();
            else Balloon(L"动态壁纸", L"上次那个 H.265 视频转码失败，已停用壁纸。");
        }
        return 0;
    }

    case WM_WP_ERROR: {
        IMFPMediaPlayer* p = reinterpret_cast<IMFPMediaPlayer*>(wParam);
        HRESULT hr = static_cast<HRESULT>(lParam);
        for (int i = 0; i < g_wallN; ++i) {
            if (g_wall[i].player && g_wall[i].player == p) {
                g_wall[i].err = hr;
                break;
            }
        }
        return 0;
    }

    case WM_TIMER: {
        if (wParam == 2) {
            WallpaperKeepPlaying();
            return 0;
        }
        if (wParam == 3) {               // 显示变更：延迟合并后处理
            KillTimer(hwnd, 3);
            ApplyAppearance();
            g_watchQuietUntil = GetTickCount() + 4000;
            if (g_wallPath.empty()) return 0;
            // 屏数没变：只挪窗口，播放器不动 —— 否则视频会跳回第 0 帧
            if (g_wallN > 0 && RelayoutOverlays()) {
                Log("displaychange: relayout only (playback untouched)");
                return 0;
            }
            Log("displaychange: rebuild wallpaper (n=%d)", g_wallN);
            g_wallRetryN = 0; g_wallRetryMs = 0;
            StartWallpaper(g_wallPath);
            return 0;
        }
        if (wParam == 4) {               // 电源恢复：延迟合并后处理
            KillTimer(hwnd, 4);
            ApplyAppearance();
            DWORD now = GetTickCount();
            g_watchQuietUntil = now + 5000;
            g_uiQuietUntil    = now + 4000;
            Log("resume: settled -> appearance + wallpaper health check");
            WallpaperHealthCheck("resume");
            return 0;
        }
        if (wParam == 1 && g_wallCheckPending) {
            KillTimer(hwnd, 1);
            g_wallCheckPending = false;
            if (!WallpaperAlive()) {
                WallpaperGiveUp(WallpaperErr());
            } else {
                Log("wallpaper: alive");
            }
        }
        return 0;
    }

    case WM_WP_LOOP: {
        // 单条播完 -> 回到开头继续（循环壁纸）
        IMFPMediaPlayer* p = reinterpret_cast<IMFPMediaPlayer*>(wParam);
        for (int i = 0; i < g_wallN; ++i) {
            if (g_wall[i].player && g_wall[i].player == p) {
                PROPVARIANT pv = {};
                pv.vt = VT_I8;              // 100ns 单位，0 = 从头
                pv.hVal.QuadPart = 0;
                p->SetPosition(MFP_POSITIONTYPE_100NS, &pv);
                p->Play();
                break;
            }
        }
        return 0;
    }

    case WM_DISPLAYCHANGE: {
        // 插拔显示器 / 改分辨率 / 唤醒时显示驱动重建 / 全屏独占程序切显示模式都会走到这里。
        // 这些时候事件经常连发好几次，而且显卡/DWM 还没稳，绝不能在消息里同步动播放器：
        // 只排一个延迟处理，连发会被同一个定时器合并成一次。
        g_watchQuietUntil = GetTickCount() + 4000;
        SetTimer(hwnd, 3, 900, nullptr);
        Log("msg: displaychange -> queued");
        return 0;
    }

    case WM_SETTINGCHANGE:
    case WM_THEMECHANGED: {
        // 主题、个性化、透明效果开关都会把 accent 冲掉；短时间内的连发只处理第一次
        if (GetTickCount() - g_lastAppearanceMs > 1500)
            ApplyAppearance();
        return 0;
    }

    case WM_WTSSESSION_CHANGE: {
        // 解锁 / 远程连接回来：shell 会重做任务栏合成，accent 被抹掉。
        // 这是"用着用着主屏变黑条"最常见的原因，必须在这里补一刀。
        if (wParam == WTS_SESSION_UNLOCK || wParam == WTS_CONSOLE_CONNECT ||
            wParam == WTS_REMOTE_CONNECT) {
            Log("session: unlock/connect -> reapply");
            ApplyAppearance();
            g_watchQuietUntil = GetTickCount() + 3000;
            g_uiQuietUntil    = GetTickCount() + 1500;
        }
        return 0;
    }

    case WM_POWERBROADCAST: {
        // 睡眠唤醒：任务栏重绘会把 accent 抹掉，壁纸设备也可能丢。
        // 但这一瞬间 GPU / DWM / explorer 都还没醒透，同步 Stop+Start 播放器
        // 可能卡在 Shutdown 里（表现为界面冻住、壁纸定格），而且通知会连发。
        // 所以这里只排一个延迟处理，2.5 秒后再重贴外观 + 做壁纸自检。
        if (wParam == PBT_APMSUSPEND) {
            Log("power: suspend");
        } else if (wParam == PBT_APMRESUMEAUTOMATIC || wParam == PBT_APMRESUMESUSPEND ||
                   wParam == PBT_APMRESUMECRITICAL) {
            Log("power: resumed (wParam=%u) -> settle in 2.5s", static_cast<unsigned>(wParam));
            g_watchQuietUntil = GetTickCount() + 8000;
            g_uiQuietUntil    = GetTickCount() + 5000;
            SetTimer(hwnd, 4, 2500, nullptr);   // 重复通知会重置同一个定时器
        }
        return 0;
    }

    case WM_DESTROY: {
        WTSUnRegisterSessionNotification(hwnd);
        InterlockedExchange(&g_running, 0);
        KillTranscode();                    // 别把 ffmpeg 留在后台
        if (g_centerThread) {
            WaitForSingleObject(g_centerThread, 2000);
            CloseHandle(g_centerThread);
            g_centerThread = nullptr;
        }
        if (g_watchThread) {
            WaitForSingleObject(g_watchThread, 2000);
            CloseHandle(g_watchThread);
            g_watchThread = nullptr;
        }

        StopWallpaper();
        if (g_mfUp) {
            MFShutdown();
            g_mfUp = false;
        }

        // 退出前恢复系统默认（主屏 + 所有副屏）
        g_curState = ACCENT_DISABLED;
        g_curColor = 0;
        HWND tb = FindWindowW(L"Shell_TrayWnd", nullptr);
        if (tb && g_pSetWCA)
            ApplyAccent(tb, ACCENT_DISABLED, 0);
        EnumWindows(EnumSecondaryProc, 0);

        if (g_trayAdded)
            Shell_NotifyIconW(NIM_DELETE, &g_nid);

        PostQuitMessage(0);
        return 0;
    }
    }

    if (g_taskbarCreatedMsg != 0 && msg == g_taskbarCreatedMsg) {
        // explorer 重启：托盘、任务栏、壁纸宿主全没了，全部重建
        Log("msg: TaskbarCreated -> rebuild all");
        AddTrayIcon();
        ApplyAppearance();
        if (!g_wallPath.empty())
            StartWallpaper(g_wallPath);
        return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// 兜底：真崩了也要把宿主藏回去，别让用户对着黑屏
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS*)
{
    if (g_hostShownByUs && g_wallHost && IsWindow(g_wallHost))
        ShowWindow(g_wallHost, SW_HIDE);
    return EXCEPTION_CONTINUE_SEARCH;
}

// ------------------------------------------------------------------
// 入口
// ------------------------------------------------------------------
int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetUnhandledExceptionFilter(CrashFilter);

    // --quit：供安装/卸载程序调用。要求已运行的实例走正常 WM_CLOSE，
    // 而不是被强杀 —— 强杀会留下可见的空 WorkerW 黑层盖住桌面。
    {
        int argc = 0;
        LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
        bool wantQuit = false;
        if (argv) {
            for (int i = 1; i < argc; ++i)
                if (!_wcsicmp(argv[i], L"--quit")) wantQuit = true;
            LocalFree(argv);
        }

        if (wantQuit) {
            HRESULT hrQ = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            g_iniPath = GetIniPath();

            HWND h = FindWindowW(L"TaskbarTunerWnd", nullptr);
            if (h) {
                PostMessageW(h, WM_CLOSE, 0, 0);
                for (int i = 0; i < 60; ++i) {      // 最多等 6 秒
                    Sleep(100);
                    if (!IsWindow(h)) break;
                }
            }
            // 无论有没有实例，都顺手清一遍残留黑层（崩溃/强杀留下的）
            HideOrphanLayers();

            if (SUCCEEDED(hrQ)) CoUninitialize();
            return 0;
        }
    }

    // mfplay / UIA 都需要 COM；UI 线程用 STA，居中线程自己另开 MTA
    HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"TaskbarTuner_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    g_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32)
        g_pSetWCA = reinterpret_cast<PFN_SetWindowCompositionAttribute>(
            GetProcAddress(user32, "SetWindowCompositionAttribute"));

    LoadConfig();

    WNDCLASSEXW wc = {};
    wc.cbSize        = sizeof(wc);
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.lpszClassName = L"TaskbarTunerWnd";
    wc.hIcon         = LoadAppIcon(GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON));
    wc.hIconSm       = LoadAppIcon(GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON));
    RegisterClassExW(&wc);

    WNDCLASSEXW ww = {};
    ww.cbSize        = sizeof(ww);
    ww.lpfnWndProc   = WallWndProc;
    ww.hInstance     = hInst;
    ww.lpszClassName = L"TaskbarTunerWall";
    ww.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&ww);

    // 顶层窗口（不能是 HWND_MESSAGE），否则收不到 TaskbarCreated 广播
    g_hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"TaskbarTunerWnd", L"",
                             WS_POPUP, 0, 0, 0, 0,
                             nullptr, nullptr, hInst, nullptr);
    if (!g_hwnd) {
        if (mutex) CloseHandle(mutex);
        return 0;
    }

    AddTrayIcon();
    ApplyAppearance();

    // 锁屏解锁是透明丢失最常见的一种：解锁后 shell 会把任务栏重新合成一遍，
    // 顺手把我们贴的 accent 抹掉。注册会话通知，解锁即重贴。
    BOOL wtsOk = WTSRegisterSessionNotification(g_hwnd, NOTIFY_FOR_THIS_SESSION);
    Log("wts register: %d", wtsOk);

    // 先把上次遗留的黑层清掉，再决定要不要上壁纸
    HideOrphanLayers();

    // 恢复上次选的动态壁纸；文件已失效就静默清掉，开机不弹窗
    if (!g_wallPath.empty()) {
        int n = StartWallpaper(g_wallPath);
        if (n == 0 && InterlockedCompareExchange(&g_tcBusy, 1, 1) == 0) {
            if (g_tcNoFfmpeg) {
                // 只是缺转码器，文件本身还在。保留配置，等用户补上 ffmpeg 就能恢复，
                // 顺便把上次可能残留的播放器关掉。
                Log("wallpaper: kept, transcoder absent");
                StopWallpaper();
            } else if (g_wallRetryable) {
                // 开机 / 休眠恢复瞬间 explorer、GPU 可能还没就绪，宿主或播放器创建失败。
                // 这不是文件的问题：保留配置，让巡检定时器退避重试，别把壁纸设置清掉。
                Log("wallpaper: host/player not ready at startup, keep path and retry");
            } else {
                Log("wallpaper: saved path unusable, cleared");
                g_wallPath.clear();
                SaveConfig();
            }
        }
    }

    g_centerThread = CreateThread(nullptr, 0, CenterThreadProc, nullptr, 0, nullptr);
    g_watchThread  = CreateThread(nullptr, 0, AccentWatchProc,  nullptr, 0, nullptr);

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (SUCCEEDED(hrCo)) CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return 0;
}
