// read-only: capture virtual screen to a 24-bit BMP for visual inspection
#define _WIN32_WINNT 0x0A00
#define WINVER       0x0A00
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <stdio.h>

int main(int argc, char** argv)
{
    HMODULE u = GetModuleHandleW(L"user32.dll");
    typedef BOOL(WINAPI* PFN)(void*);
    PFN p = (PFN)GetProcAddress(u, "SetProcessDpiAwarenessContext");
    if (p) p((void*)-4);

    int x = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int h = GetSystemMetrics(SM_CYVIRTUALSCREEN);

    int div = (argc > 2) ? atoi(argv[2]) : 1;
    if (div < 1) div = 1;

    HDC sdc = GetDC(nullptr);
    HDC mdc = CreateCompatibleDC(sdc);
    HBITMAP bmp = CreateCompatibleBitmap(sdc, w, h);
    HGDIOBJ old = SelectObject(mdc, bmp);
    BitBlt(mdc, 0, 0, w, h, sdc, x, y, SRCCOPY);
    SelectObject(mdc, old);

    int ow = w / div, oh = h / div;
    BITMAPFILEHEADER fh = {0};
    BITMAPINFOHEADER ih = {0};
    int rowBytes = ((ow * 3 + 3) / 4) * 4;
    int imgSize = rowBytes * oh;

    ih.biSize = sizeof(ih); ih.biWidth = ow; ih.biHeight = oh;
    ih.biPlanes = 1; ih.biBitCount = 24; ih.biCompression = BI_RGB;
    ih.biSizeImage = imgSize;
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(ih);
    fh.bfSize = fh.bfOffBits + imgSize;

    unsigned char* buf = (unsigned char*)VirtualAlloc(nullptr, imgSize,
        MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    BITMAPINFO bi = {0};
    bi.bmiHeader = ih;
    if (div == 1) {
        GetDIBits(mdc, bmp, 0, h, buf, &bi, DIB_RGB_COLORS);
    } else {
        HDC sdc2 = CreateCompatibleDC(sdc);
        HBITMAP smbmp = CreateCompatibleBitmap(sdc, ow, oh);
        HGDIOBJ o2 = SelectObject(sdc2, smbmp);
        SetStretchBltMode(sdc2, HALFTONE);
        SetBrushOrgEx(sdc2, 0, 0, nullptr);
        StretchBlt(sdc2, 0, 0, ow, oh, mdc, 0, 0, w, h, SRCCOPY);
        SelectObject(sdc2, o2);
        GetDIBits(sdc2, smbmp, 0, oh, buf, &bi, DIB_RGB_COLORS);
        DeleteObject(smbmp);
        DeleteDC(sdc2);
    }

    const char* out = (argc > 1) ? argv[1] : "shot.bmp";
    FILE* f = nullptr;
    fopen_s(&f, out, "wb");
    if (f) {
        fwrite(&fh, sizeof(fh), 1, f);
        fwrite(&ih, sizeof(ih), 1, f);
        fwrite(buf, imgSize, 1, f);
        fclose(f);
        printf("saved %s  %dx%d (from %dx%d, div=%d)\n", out, ow, oh, w, h, div);
    }

    VirtualFree(buf, 0, MEM_RELEASE);
    DeleteObject(bmp);
    DeleteDC(mdc);
    ReleaseDC(nullptr, sdc);
    return 0;
}
