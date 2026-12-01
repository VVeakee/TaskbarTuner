// 试探：把文件里幸存下来的 hvcC 参数集喂给各解码器 MFT，看谁能接 HEVC。
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <mferror.h>
#include <stdio.h>
#include <vector>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

static const char* W2A(const wchar_t* w, char* buf, int cb)
{
    WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, cb, nullptr, nullptr);
    return buf;
}

static std::vector<BYTE> g_hvcc;

// 从 mp4 里抠出 hvcC 盒子体（作为 MF_MT_MPEG_SEQUENCE_HEADER）
static bool LoadHvcc(const wchar_t* path)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz; GetFileSizeEx(h, &sz);
    std::vector<BYTE> buf(static_cast<size_t>(sz.QuadPart));
    DWORD got = 0;
    ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &got, nullptr);
    CloseHandle(h);

    for (size_t i = 4; i + 4 < buf.size(); ++i) {
        if (memcmp(&buf[i], "hvcC", 4) == 0) {
            DWORD boxSize = (buf[i - 4] << 24) | (buf[i - 3] << 16) | (buf[i - 2] << 8) | buf[i - 1];
            size_t body = i + 4;
            size_t end = i - 4 + boxSize;
            if (boxSize >= 8 && end <= buf.size()) {
                g_hvcc.assign(buf.begin() + body, buf.begin() + end);
                printf("hvcC 找到: body=%zu 字节\n", g_hvcc.size());
                return true;
            }
        }
    }
    return false;
}

static void TryMft(IMFActivate* act, int idx)
{
    WCHAR name[256] = L"(no name)";
    UINT32 len = 0;
    act->GetString(MFT_FRIENDLY_NAME_Attribute, name, 256, &len);

    IMFTransform* tf = nullptr;
    HRESULT hr = act->ActivateObject(__uuidof(IMFTransform), reinterpret_cast<void**>(&tf));
    if (FAILED(hr) || !tf) {
        char nb[512]; printf("%2d. %-46s 激活失败 0x%08X\n", idx, W2A(name, nb, 512), (unsigned)hr);
        return;
    }

    // 硬件 MFT 需要先解锁异步模式
    IMFAttributes* at = nullptr;
    if (SUCCEEDED(tf->GetAttributes(&at)) && at) {
        at->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
        at->Release();
    }

    IMFMediaType* mt = nullptr;
    MFCreateMediaType(&mt);
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    mt->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_HEVC);
    MFSetAttributeSize(mt, MF_MT_FRAME_SIZE, 1920, 1080);
    mt->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    mt->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    if (!g_hvcc.empty())
        mt->SetBlob(MF_MT_MPEG_SEQUENCE_HEADER, g_hvcc.data(),
                    static_cast<UINT32>(g_hvcc.size()));

    HRESULT hs = tf->SetInputType(0, mt, 0);
    mt->Release();

    if (SUCCEEDED(hs)) {
        char nb[512]; printf("%2d. %-46s ** 接受 HEVC **\n", idx, W2A(name, nb, 512));
    } else {
        char nb[512]; printf("%2d. %-46s 拒绝 0x%08X\n", idx, W2A(name, nb, 512), (unsigned)hs);
    }
    tf->Release();
}

int wmain(int argc, wchar_t** argv)
{
    SetConsoleOutputCP(CP_UTF8);
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION);

    if (argc > 1) LoadHvcc(argv[1]);

    IMFActivate** acts = nullptr;
    UINT32 n = 0;
    HRESULT hr = MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_ALL,
                           nullptr, nullptr, &acts, &n);
    printf("枚举到 %u 个视频解码器 (hr=0x%08X)\n\n", n, (unsigned)hr);
    for (UINT32 i = 0; i < n; ++i) {
        TryMft(acts[i], static_cast<int>(i) + 1);
        acts[i]->Release();
    }
    CoTaskMemFree(acts);

    MFShutdown();
    CoUninitialize();
    return 0;
}
