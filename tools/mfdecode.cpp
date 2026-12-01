// 决定性测试：要求 SourceReader 把视频解成 NV12。
// 能设上且读出的帧是数 MB 级的裸帧 = 真解码；失败或读到几十 KB = 只是把压缩数据透传。
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <stdio.h>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { printf("usage: mfdecode <file>\n"); return 2; }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION);

    IMFSourceReader* rd = nullptr;
    HRESULT hr = MFCreateSourceReaderFromURL(argv[1], nullptr, &rd);
    printf("open hr=0x%08X\n", (unsigned)hr);
    if (FAILED(hr)) return 1;

    rd->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
    rd->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

    IMFMediaType* want = nullptr;
    MFCreateMediaType(&want);
    want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    want->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);

    HRESULT hs = rd->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, want);
    printf("要求输出 NV12 -> hr=0x%08X  %s\n", (unsigned)hs,
           SUCCEEDED(hs) ? "【解码器存在】" : "【没有解码器】");
    want->Release();

    if (SUCCEEDED(hs)) {
        IMFMediaType* cur = nullptr;
        if (SUCCEEDED(rd->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &cur)) && cur) {
            UINT32 w = 0, hgt = 0;
            MFGetAttributeSize(cur, MF_MT_FRAME_SIZE, &w, &hgt);
            GUID sub = GUID_NULL; cur->GetGUID(MF_MT_SUBTYPE, &sub);
            printf("实际输出: %ux%u  subtype fourcc=%c%c%c%c\n", w, hgt,
                   (char)(sub.Data1 & 0xff), (char)((sub.Data1 >> 8) & 0xff),
                   (char)((sub.Data1 >> 16) & 0xff), (char)((sub.Data1 >> 24) & 0xff));
            cur->Release();
        }
        for (int i = 0; i < 5; ++i) {
            DWORD flags = 0; LONGLONG ts = 0; IMFSample* s = nullptr;
            HRESULT hr2 = rd->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0,
                                         nullptr, &flags, &ts, &s);
            if (FAILED(hr2)) { printf("  frame %d ReadSample hr=0x%08X\n", i, (unsigned)hr2); break; }
            if (s) {
                DWORD len = 0;
                IMFMediaBuffer* b = nullptr;
                if (SUCCEEDED(s->ConvertToContiguousBuffer(&b)) && b) {
                    b->GetCurrentLength(&len);
                    b->Release();
                }
                printf("  frame %d  ts=%lld  bytes=%u (%.2f MB)\n", i, ts, len, len / 1048576.0);
                s->Release();
            } else {
                printf("  frame %d 空样本 flags=0x%08X\n", i, (unsigned)flags);
            }
        }
    }

    rd->Release();
    MFShutdown();
    CoUninitialize();
    return 0;
}
