// mfprobe: 用 Media Foundation SourceReader 打开文件，报告能否解码
#define _WIN32_WINNT 0x0A00
#define WINVER       0x0A00
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <stdio.h>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

static const char* HrName(HRESULT hr)
{
    switch ((unsigned)hr) {
    case 0xC00D36C4: return "MF_E_UNSUPPORTED_BYTESTREAM_TYPE";
    case 0xC00D36E5: return "MF_E_INVALID_FORMAT(no moov / bad index)";
    case 0xC00D36B4: return "MF_E_UNSUPPORTED_BYTESTREAM_FORMAT";
    case 0xC00D5212: return "MF_E_TOPO_CODEC_NOT_FOUND(no decoder)";
    case 0x80070002: return "file not found";
    }
    return "";
}

int wmain(int argc, wchar_t** argv)
{
    if (argc < 2) { printf("usage: mfprobe <file>\n"); return 2; }
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);

    IMFSourceReader* rd = nullptr;
    HRESULT hr = MFCreateSourceReaderFromURL(argv[1], nullptr, &rd);
    printf("open      : 0x%08X %s\n", (unsigned)hr, HrName(hr));
    if (FAILED(hr) || !rd) { printf("=> 打不开\n"); return 1; }

    // 枚举流（SourceReader 没有 PresentationDescriptor，按索引试）
    int videoStream = -1;
    for (DWORD i = 0; i < 8; ++i) {
        IMFMediaType* mt = nullptr;
        HRESULT h2 = rd->GetNativeMediaType(i, 0, &mt);
        if (h2 == MF_E_INVALIDSTREAMNUMBER) break;
        if (FAILED(h2) || !mt) continue;
        GUID major = GUID_NULL, sub = GUID_NULL;
        mt->GetGUID(MF_MT_MAJOR_TYPE, &major);
        mt->GetGUID(MF_MT_SUBTYPE, &sub);
        UINT32 w = 0, h = 0, num = 0, den = 0;
        MFGetAttributeSize(mt, MF_MT_FRAME_SIZE, &w, &h);
        MFGetAttributeRatio(mt, MF_MT_FRAME_RATE, &num, &den);
        printf("  stream %u  %s  %ux%u  fps=%u/%u  fourcc=%c%c%c%c\n", (unsigned)i,
               (major == MFMediaType_Video) ? "video" : (major == MFMediaType_Audio ? "audio" : "other"),
               w, h, num, den,
               (char)((sub.Data1 >> 0) & 0xff), (char)((sub.Data1 >> 8) & 0xff),
               (char)((sub.Data1 >> 16) & 0xff), (char)((sub.Data1 >> 24) & 0xff));
        if (major == MFMediaType_Video && videoStream < 0) videoStream = (int)i;
        mt->Release();
    }
    printf("video stream = %d\n", videoStream);

    int got = 0;
    if (videoStream >= 0) rd->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
    for (int k = 0; k < 5; ++k) {
        DWORD flags = 0; LONGLONG ts = 0; IMFSample* s = nullptr;
        hr = rd->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &s);
        if (FAILED(hr)) { printf("ReadSample: 0x%08X %s\n", (unsigned)hr, HrName(hr)); break; }
        if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { printf("  end of stream at sample %d\n", k); break; }
        if (s) {
            DWORD len = 0; s->GetTotalLength(&len);
            printf("  frame %d  ts=%lld  bytes=%u\n", k, ts, (unsigned)len);
            s->Release();
            ++got;
        }
    }
    printf("=> %s (decoded %d frames)\n", got > 0 ? "OK 可解码" : "无法解码", got);

    rd->Release();
    MFShutdown();
    return got > 0 ? 0 : 1;
}
