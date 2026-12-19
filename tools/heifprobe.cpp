// 枚举本机 WIC 编解码器，确认 HEIF 支持情况
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincodec.h>
#include <cstdio>

static void list(IWICImagingFactory *f, WICComponentType type, const char *tag)
{
    IWICComponentEnumerator *e = nullptr;
    HRESULT hr = f->CreateComponentEnumerator(type, WICComponentEnumerateDefault, &e);
    if (FAILED(hr))
    {
        printf("%s: enum failed 0x%08lX\n", tag, (unsigned long)hr);
        return;
    }
    printf("---- %s ----\n", tag);
    IWICComponentInfo *info = nullptr;
    ULONG n = 0;
    while (e->Next(1, (IUnknown **)&info, &n) == S_OK && n == 1)
    {
        UINT len = 0;
        wchar_t name[256] = {};
        if (SUCCEEDED(info->GetFriendlyName(256, name, &len)) && len > 0)
            printf("  %ls\n", name);
        else
            printf("  (no name)\n");

        if (type == WICEncoder)
        {
            IWICBitmapEncoderInfo *bi = nullptr;
            if (SUCCEEDED(info->QueryInterface(IID_IWICBitmapEncoderInfo, (void **)&bi)))
            {
                GUID g = {};
                if (SUCCEEDED(bi->GetContainerFormat(&g)))
                {
                    printf("      container={%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}\n",
                           g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1], g.Data4[2],
                           g.Data4[3], g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
                }
                bi->Release();
            }
        }
        info->Release();
    }
    e->Release();
}

int main()
{
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    IWICImagingFactory *f = nullptr;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory,
                     (void **)&f);
    list(f, WICDecoder, "decoders");
    list(f, WICEncoder, "encoders");
    f->Release();
    CoUninitialize();
    return 0;
}
