// 无界面 mfplay 测试：走与主程序完全相同的 MFPCreateMediaPlayer 路径，
// 只报事件与结果，不显示窗口。
#include <windows.h>
#include <mfapi.h>
#include <mfplay.h>
#include <mfidl.h>
#include <stdio.h>

#pragma comment(lib, "mfplay.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")

static volatile LONG g_done  = 0;
static volatile LONG g_got   = 0;
static HRESULT       g_err   = S_OK;
static LONG          g_frames = 0;

class Cb : public IMFPMediaPlayerCallback
{
public:
    STDMETHOD_(ULONG, AddRef)()  { return 2; }
    STDMETHOD_(ULONG, Release)() { return 1; }
    STDMETHOD(QueryInterface)(REFIID riid, void** ppv)
    {
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFPMediaPlayerCallback)) {
            *ppv = static_cast<IMFPMediaPlayerCallback*>(this);
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHOD_(void, OnMediaPlayerEvent)(MFP_EVENT_HEADER* h)
    {
        switch (h->eEventType) {
        case MFP_EVENT_TYPE_PLAY:
            printf("  event: PLAY (开始播放)\n");
            InterlockedIncrement(&g_got);
            break;
        case MFP_EVENT_TYPE_MEDIAITEM_SET:
            printf("  event: MEDIAITEM_SET (媒体就绪)\n");
            InterlockedIncrement(&g_got);
            break;
        case MFP_EVENT_TYPE_PLAYBACK_ENDED:
            printf("  event: PLAYBACK_ENDED\n");
            InterlockedIncrement(&g_done);
            break;
        case MFP_EVENT_TYPE_ERROR:
            g_err = h->hrEvent;
            printf("  event: ERROR hr=0x%08X\n", (unsigned)h->hrEvent);
            InterlockedIncrement(&g_done);
            break;
        case MFP_EVENT_TYPE_MEDIAITEM_CREATED:
            printf("  event: MEDIAITEM_CREATED\n");
            break;
        default: break;
        }
    }
};

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { printf("usage: mfplaytest <file> [seconds]\n"); return 2; }
    int secs = (argc > 2) ? _wtoi(argv[2]) : 5;

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);

    HWND w = CreateWindowExW(0, L"STATIC", L"t", WS_POPUP, 0, 0, 320, 180,
                             nullptr, nullptr, nullptr, nullptr);

    Cb cb;
    IMFPMediaPlayer* pl = nullptr;
    HRESULT hr = MFPCreateMediaPlayer(argv[1], FALSE, MFP_OPTION_NONE, &cb, w, &pl);
    printf("MFPCreateMediaPlayer hr=0x%08X\n", (unsigned)hr);
    if (FAILED(hr) || !pl) { printf("=> 打不开\n"); return 1; }

    pl->SetMute(TRUE);
    hr = pl->Play();
    printf("Play hr=0x%08X\n", (unsigned)hr);

    DWORD t0 = GetTickCount();
    while ((GetTickCount() - t0) < (DWORD)secs * 1000) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (InterlockedCompareExchange(&g_done, 0, 0)) break;
        Sleep(20);
    }

    printf("\n结果: started=%ld ended=%ld err=0x%08X\n",
           (long)g_got, (long)g_done, (unsigned)g_err);
    printf("=> %s\n", (g_got > 0 && g_err == S_OK) ? "可播放" : "不能播放");

    pl->Shutdown();
    pl->Release();
    DestroyWindow(w);
    MFShutdown();
    CoUninitialize();
    return 0;
}
