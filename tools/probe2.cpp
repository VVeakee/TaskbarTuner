// read-only probe: measure taskbar buttons via UIA, exactly as the app does.
#define _WIN32_WINNT 0x0A00
#define WINVER       0x0A00
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <uiautomation.h>
#include <stdio.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "uiautomationcore.lib")

static IUIAutomation* g_uia = nullptr;
static IUIAutomationTreeWalker* g_walker = nullptr;

static IUIAutomationElement* FindList(HWND tray)
{
    IUIAutomationElement* t = nullptr;
    if (FAILED(g_uia->ElementFromHandle(tray, &t)) || !t) return nullptr;
    VARIANT v; VariantInit(&v);
    v.vt = VT_BSTR; v.bstrVal = SysAllocString(L"MSTaskListWClass");
    IUIAutomationCondition* c = nullptr;
    g_uia->CreatePropertyCondition(UIA_ClassNamePropertyId, v, &c);
    VariantClear(&v);
    IUIAutomationElement* list = nullptr;
    if (c) { t->FindFirst(TreeScope_Descendants, c, &list); c->Release(); }
    t->Release();
    return list;
}

static void Report(HWND tray, const char* tag)
{
    IUIAutomationElement* list = FindList(tray);
    if (!list) { printf("[%s] no list\n", tag); return; }

    RECT tr = {}; GetWindowRect(tray, &tr);
    int barW = (int)(tr.right - tr.left);
    int tgt = (int)tr.left + barW / 2;

    printf("[%s] bar L=%ld R=%ld W=%d  target_center=%d\n", tag, tr.left, tr.right, barW, tgt);

    IUIAutomationElement* c = nullptr;
    g_walker->GetFirstChildElement(list, &c);
    int idx = 0, firstL = 0, lastR = 0;
    while (c && idx < 14) {
        RECT r = {}; c->get_CurrentBoundingRectangle(&r);
        BSTR nm = nullptr; c->get_CurrentName(&nm);
        BSTR cl = nullptr; c->get_CurrentClassName(&cl);
        printf("    [%2d] %-24ls %-22ls %5ld..%-5ld W=%ld\n", idx,
            cl ? cl : L"?", nm ? nm : L"?", r.left, r.right, r.right - r.left);
        if (idx == 0) firstL = (int)r.left;
        lastR = (r.right > r.left) ? (int)r.right : (int)r.left;
        if (nm) SysFreeString(nm);
        if (cl) SysFreeString(cl);
        IUIAutomationElement* nx = nullptr;
        g_walker->GetNextSiblingElement(c, &nx);
        c->Release(); c = nx; ++idx;
    }
    if (c) c->Release();

    int cur = (firstL + lastR) / 2;
    printf("    -> span %d..%d size=%d cur_center=%d dx_needed=%d\n",
        firstL, lastR, lastR - firstL, cur, tgt - cur);
    list->Release();
}

int main()
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                __uuidof(IUIAutomation), (void**)&g_uia)) || !g_uia) {
        printf("uia init failed\n"); return 1;
    }
    g_uia->get_ControlViewWalker(&g_walker);

    HWND t = FindWindowW(L"Shell_TrayWnd", nullptr);
    if (t) Report(t, "main");
    HWND s = nullptr; int i = 0;
    while ((s = FindWindowExW(nullptr, s, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr) {
        char tag[16]; sprintf_s(tag, "sec%d", ++i);
        Report(s, tag);
    }
    return 0;
}
