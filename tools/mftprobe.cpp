// 枚举 Media Foundation 视频解码器 MFT，判断本机到底有没有 HEVC 解码能力。
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mftransform.h>
#include <stdio.h>

#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "advapi32.lib")

static void FourCC(const GUID& g, char* out)
{
    // 常见视频子类型前 4 字节就是 fourcc（小端）
    unsigned v = g.Data1;
    out[0] = (char)(v & 0xff);
    out[1] = (char)((v >> 8) & 0xff);
    out[2] = (char)((v >> 16) & 0xff);
    out[3] = (char)((v >> 24) & 0xff);
    out[4] = 0;
    for (int i = 0; i < 4; ++i)
        if (out[i] < 32 || out[i] > 126) out[i] = '?';
}

static void DumpList(const char* tag, const MFT_REGISTER_TYPE_INFO* inFilter)
{
    IMFActivate** acts = nullptr;
    UINT32 n = 0;
    HRESULT hr = MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_ALL,
                           inFilter, nullptr, &acts, &n);
    printf("[%s] hr=0x%08X  count=%u\n", tag, (unsigned)hr, n);
    if (FAILED(hr)) return;

    for (UINT32 i = 0; i < n; ++i) {
        WCHAR name[256] = L"";
        UINT32 len = 0;
        acts[i]->GetString(MFT_FRIENDLY_NAME_Attribute, name, 256, &len);
        if (!name[0]) wcscpy_s(name, L"(no name)");

        GUID clsid = GUID_NULL;
        acts[i]->GetGUID(MFT_TRANSFORM_CLSID_Attribute, &clsid);

        // 取输入类型列表
        char types[512] = "";
        IMFTransform* tf = nullptr;
        if (SUCCEEDED(acts[i]->ActivateObject(__uuidof(IMFTransform),
                                              reinterpret_cast<void**>(&tf))) && tf) {
            for (DWORD k = 0; k < 8; ++k) {
                IMFMediaType* mt = nullptr;
                if (FAILED(tf->GetInputAvailableType(0, k, &mt)) || !mt) break;
                GUID sub = GUID_NULL;
                mt->GetGUID(MF_MT_SUBTYPE, &sub);
                char fcc[8];
                FourCC(sub, fcc);
                if (strlen(types)) strcat_s(types, ",");
                strcat_s(types, fcc);
                mt->Release();
            }
            tf->Release();
        }
        wprintf(L"  %2u. %s\n", i + 1, name);
        printf("      in=[%s]  clsid={%08lX-...}\n", types, clsid.Data1);
        acts[i]->Release();
    }
    CoTaskMemFree(acts);
}

int wmain(int argc, wchar_t** argv)
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    MFStartup(MF_VERSION, MFSTARTUP_LITE);

    printf("=== HEVC (H.265) 解码器 ===\n");
    MFT_REGISTER_TYPE_INFO hevcIn = { MFMediaType_Video, MFVideoFormat_HEVC };
    DumpList("HEVC main", &hevcIn);

    MFT_REGISTER_TYPE_INFO hevcEsIn = { MFMediaType_Video, MFVideoFormat_HEVC_ES };
    DumpList("HEVC ES ", &hevcEsIn);

    printf("\n=== 全部视频解码器（含输入类型）===\n");
    DumpList("ALL", nullptr);

    printf("\n=== 系统里注册的 HEVC 相关 CLSID（注册表直查）===\n");
    {
        HKEY k = nullptr;
        if (RegOpenKeyExW(HKEY_CLASSES_ROOT, L"CLSID", 0, KEY_READ, &k) == ERROR_SUCCESS) {
            int shown = 0;
            for (DWORD i = 0; i < 20000 && shown < 12; ++i) {
                WCHAR sub[64];
                DWORD cl = 64;
                if (RegEnumKeyExW(k, i, sub, &cl, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS)
                    break;
                WCHAR path[512];
                swprintf_s(path, L"CLSID\\%s\\InprocServer32", sub);
                HKEY s = nullptr;
                if (RegOpenKeyExW(HKEY_CLASSES_ROOT, path, 0, KEY_READ, &s) == ERROR_SUCCESS) {
                    WCHAR dll[MAX_PATH];
                    DWORD cb = sizeof(dll), type = 0;
                    if (RegQueryValueExW(s, nullptr, nullptr, &type,
                                         reinterpret_cast<LPBYTE>(dll), &cb) == ERROR_SUCCESS) {
                        if (wcsstr(dll, L"hevc") || wcsstr(dll, L"H265") || wcsstr(dll, L"h265")) {
                            wprintf(L"  %s -> %s\n", sub, dll);
                            ++shown;
                        }
                    }
                    RegCloseKey(s);
                }
            }
            if (!shown) printf("  (无 hevc/h265 解码 dll 注册)\n");
            RegCloseKey(k);
        }
    }

    MFShutdown();
    CoUninitialize();
    return 0;
}
