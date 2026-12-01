// read-only: PrintWindow each wallpaper overlay and report luminance (is the video actually drawing?)
#define _WIN32_WINNT 0x0A00
#define WINVER       0x0A00
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <stdio.h>

static int g_idx = 0;

static void Grab(HWND h)
{
    RECT r; GetWindowRect(h, &r);
    int w = (int)(r.right - r.left), ht = (int)(r.bottom - r.top);
    if (w <= 0 || ht <= 0) return;

    HDC sdc = GetDC(nullptr);
    HDC mdc = CreateCompatibleDC(sdc);
    HBITMAP bmp = CreateCompatibleBitmap(sdc, w, ht);
    HGDIOBJ old = SelectObject(mdc, bmp);
    BOOL okPrint = PrintWindow(h, mdc, 2 /*PW_RENDERFULLCONTENT*/);

    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = ht;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    unsigned char* buf = (unsigned char*)VirtualAlloc(nullptr, (size_t)w * ht * 4,
        MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    GetDIBits(mdc, bmp, 0, ht, buf, &bi, DIB_RGB_COLORS);

    unsigned long long sum = 0; int mx = 0; long nonBlack = 0;
    for (long i = 0; i < (long)w * ht; ++i) {
        unsigned char b = buf[i * 4], g = buf[i * 4 + 1], rr = buf[i * 4 + 2];
        int lum = (b * 114 + g * 587 + rr * 299) / 1000;
        sum += lum;
        if (lum > mx) mx = lum;
        if (lum > 12) ++nonBlack;
    }
    double avg = (double)sum / ((double)w * ht);
    printf("overlay[%d] hwnd=%p %dx%d printOk=%d  avg_lum=%.1f max=%d nonBlack=%.1f%%\n",
        g_idx++, (void*)h, w, ht, okPrint ? 1 : 0, avg, mx,
        100.0 * nonBlack / ((double)w * ht));

    if (g_idx == 1) {
        int ow = w / 2, oh = ht / 2;
        HDC sdc2 = CreateCompatibleDC(sdc);
        HBITMAP smbmp = CreateCompatibleBitmap(sdc, ow, oh);
        HGDIOBJ o2 = SelectObject(sdc2, smbmp);
        SetStretchBltMode(sdc2, HALFTONE);
        SetBrushOrgEx(sdc2, 0, 0, nullptr);
        StretchBlt(sdc2, 0, 0, ow, oh, mdc, 0, 0, w, ht, SRCCOPY);
        SelectObject(sdc2, o2);

        BITMAPINFO bi2 = {0};
        bi2.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi2.bmiHeader.biWidth = ow;
        bi2.bmiHeader.biHeight = oh;
        bi2.bmiHeader.biPlanes = 1;
        bi2.bmiHeader.biBitCount = 24;
        bi2.bmiHeader.biCompression = BI_RGB;
        int rowBytes = ((ow * 3 + 3) / 4) * 4, imgSize = rowBytes * oh;
        unsigned char* b24 = (unsigned char*)VirtualAlloc(nullptr, imgSize,
            MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        GetDIBits(sdc2, smbmp, 0, oh, b24, &bi2, DIB_RGB_COLORS);

        char name[64]; sprintf_s(name, "wall_small_%d.bmp", g_idx);
        BITMAPFILEHEADER fh = {0}; BITMAPINFOHEADER ih = {0};
        ih.biSize = sizeof(ih); ih.biWidth = ow; ih.biHeight = oh;
        ih.biPlanes = 1; ih.biBitCount = 24; ih.biCompression = BI_RGB; ih.biSizeImage = imgSize;
        fh.bfType = 0x4D42; fh.bfOffBits = sizeof(fh) + sizeof(ih);
        fh.bfSize = fh.bfOffBits + imgSize;
        FILE* f = nullptr; fopen_s(&f, name, "wb");
        if (f) { fwrite(&fh, sizeof(fh), 1, f); fwrite(&ih, sizeof(ih), 1, f); fwrite(b24, imgSize, 1, f); fclose(f); }
        printf("   saved %s (%dx%d)\n", name, ow, oh);
        VirtualFree(b24, 0, MEM_RELEASE);
        DeleteObject(smbmp);
        DeleteDC(sdc2);
    }

    SelectObject(mdc, old);
    VirtualFree(buf, 0, MEM_RELEASE);
    DeleteObject(bmp);
    DeleteDC(mdc);
    ReleaseDC(nullptr, sdc);
}

static BOOL CALLBACK Scan(HWND h, LPARAM)
{
    wchar_t cls[128] = {0};
    GetClassNameW(h, cls, 128);
    if (wcscmp(cls, L"TaskbarTunerWall") == 0) Grab(h);
    HWND c = nullptr;
    while ((c = FindWindowExW(h, c, nullptr, nullptr)) != nullptr) Scan(c, 0);
    return TRUE;
}

int main()
{
    EnumWindows(Scan, 0);
    if (g_idx == 0) printf("no overlay window\n");
    return 0;
}
