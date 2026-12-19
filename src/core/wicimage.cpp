#include "wicimage.h"

#ifdef Q_OS_WIN

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wincodec.h>
#include <shlwapi.h>

#include <QMutex>

namespace wic {
namespace {

// Windows SDK 的 GUID_ContainerFormatHeif
const GUID kHeifContainer = {0xE1E62521, 0x6787, 0x405B,
                             {0xA3, 0xEB, 0x6A, 0x20, 0xE1, 0xD3, 0x6E, 0x0D}};

IWICImagingFactory *factory()
{
    static IWICImagingFactory *f = nullptr;
    static QMutex mutex;
    QMutexLocker lock(&mutex);
    if (!f) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                         IID_IWICImagingFactory, reinterpret_cast<void **>(&f));
    }
    return f;
}

} // namespace

QImage load(const QString &path, QString *error)
{
    IWICImagingFactory *f = factory();
    if (!f) {
        if (error)
            *error = QStringLiteral("WIC 初始化失败");
        return QImage();
    }

    IWICBitmapDecoder *decoder = nullptr;
    HRESULT hr = f->CreateDecoderFromFilename(reinterpret_cast<const wchar_t *>(path.utf16()),
                                              nullptr, GENERIC_READ,
                                              WICDecodeMetadataCacheOnDemand, &decoder);
    if (FAILED(hr) || !decoder) {
        if (error)
            *error = QStringLiteral("系统缺少 HEIF 图像扩展或文件无法识别（0x%1）")
                         .arg(uint(hr), 8, 16, QLatin1Char('0'));
        return QImage();
    }

    IWICBitmapFrameDecode *frame = nullptr;
    if (FAILED(decoder->GetFrame(0, &frame)) || !frame) {
        if (error)
            *error = QStringLiteral("HEIF 解码失败：无法获取图像帧");
        decoder->Release();
        return QImage();
    }

    IWICFormatConverter *conv = nullptr;
    QImage out;
    if (SUCCEEDED(f->CreateFormatConverter(&conv)) && conv
        && SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppBGRA,
                                      WICBitmapDitherTypeNone, nullptr, 0.0,
                                      WICBitmapPaletteTypeCustom))) {
        UINT w = 0, h = 0;
        conv->GetSize(&w, &h);
        if (w > 0 && h > 0) {
            out = QImage(int(w), int(h), QImage::Format_ARGB32);
            for (int y = 0; y < out.height(); ++y) {
                conv->CopyPixels(nullptr, UINT(out.bytesPerLine()),
                                 UINT(out.bytesPerLine()),
                                 out.scanLine(y));
            }
        }
    }
    if (conv)
        conv->Release();
    frame->Release();
    decoder->Release();

    if (out.isNull() && error)
        *error = QStringLiteral("HEIF 解码失败");
    return out;
}

bool canEncodeHeif()
{
    IWICImagingFactory *f = factory();
    if (!f)
        return false;
    static int cached = -1;
    static QMutex mutex;
    QMutexLocker lock(&mutex);
    if (cached < 0) {
        IWICBitmapEncoder *enc = nullptr;
        cached = SUCCEEDED(f->CreateEncoder(kHeifContainer, nullptr, &enc)) && enc ? 1 : 0;
        if (enc)
            enc->Release();
    }
    return cached == 1;
}

bool saveHeif(const QImage &image, const QString &path, QString *error)
{
    IWICImagingFactory *f = factory();
    if (!f || !canEncodeHeif()) {
        if (error)
            *error = QStringLiteral("本机没有可用的 HEIF 编码器");
        return false;
    }

    IWICBitmapEncoder *enc = nullptr;
    HRESULT hr = f->CreateEncoder(kHeifContainer, nullptr, &enc);
    if (FAILED(hr) || !enc) {
        if (error)
            *error = QStringLiteral("HEIF 编码器创建失败（0x%1）").arg(uint(hr), 8, 16, QLatin1Char('0'));
        return false;
    }

    IStream *stream = nullptr;
    hr = SHCreateStreamOnFileEx(reinterpret_cast<const wchar_t *>(path.utf16()),
                                STGM_CREATE | STGM_WRITE | STGM_SHARE_EXCLUSIVE,
                                FILE_ATTRIBUTE_NORMAL, TRUE, nullptr, &stream);
    if (FAILED(hr) || !stream) {
        if (error)
            *error = QStringLiteral("无法创建输出文件");
        enc->Release();
        return false;
    }

    bool ok = false;
    QImage src = image;
    if (src.format() != QImage::Format_ARGB32)
        src = src.convertToFormat(QImage::Format_ARGB32);

    if (SUCCEEDED(enc->Initialize(stream, WICBitmapEncoderNoCache))) {
        IWICBitmapFrameEncode *frame = nullptr;
        IPropertyBag2 *props = nullptr;
        if (SUCCEEDED(enc->CreateNewFrame(&frame, &props)) && frame) {
            if (SUCCEEDED(frame->Initialize(props))) {
                const UINT w = UINT(src.width()), h = UINT(src.height());
                frame->SetSize(w, h);
                WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
                frame->SetPixelFormat(&fmt);
                ok = SUCCEEDED(frame->WritePixels(h, UINT(src.bytesPerLine()),
                                                  UINT(src.bytesPerLine() * h),
                                                  src.bits()));
            }
            frame->Commit();
            frame->Release();
        }
        if (props)
            props->Release();
        enc->Commit();
    }
    stream->Release();
    enc->Release();

    if (!ok && error)
        *error = QStringLiteral("HEIF 编码失败");
    return ok;
}

} // namespace wic

#else // !Q_OS_WIN

namespace wic {

QImage load(const QString &, QString *error)
{
    if (error)
        *error = QStringLiteral("当前平台不支持 HEIF");
    return QImage();
}

bool canEncodeHeif()
{
    return false;
}

bool saveHeif(const QImage &, const QString &, QString *error)
{
    if (error)
        *error = QStringLiteral("当前平台不支持 HEIF");
    return false;
}

} // namespace wic

#endif
