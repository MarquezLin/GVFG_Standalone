#include "gvfg_osd_core.h"

#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

using Microsoft::WRL::ComPtr;

namespace
{
struct MeasuredTextLayout
{
    ComPtr<IDWriteTextLayout> layout;
    uint32_t width = 0;
    uint32_t height = 0;
    float drawOffsetX = 0;
    float drawOffsetY = 0;
};

struct OsdContext
{
    ComPtr<IWICImagingFactory> wic;
    ComPtr<ID2D1Factory> d2d;
    ComPtr<IDWriteFactory> dwrite;
    bool ownsComInitialization = false;
    std::string cachedText;
    std::string cachedFontFamily;
    uint32_t cachedFontSizePx = 0;
    MeasuredTextLayout cachedLayout;

    ~OsdContext()
    {
        cachedLayout.layout.Reset();
        dwrite.Reset();
        d2d.Reset();
        wic.Reset();
        if (ownsComInitialization)
            CoUninitialize();
    }
};

uint8_t clampByte(double value)
{
    return static_cast<uint8_t>(std::clamp(std::lround(value), 0L, 255L));
}

struct Yuv8
{
    uint8_t y;
    uint8_t u;
    uint8_t v;
};

Yuv8 rgbToBt709Limited(uint32_t rgb)
{
    const double r = static_cast<double>((rgb >> 16) & 0xffu);
    const double g = static_cast<double>((rgb >> 8) & 0xffu);
    const double b = static_cast<double>(rgb & 0xffu);
    return {
        clampByte(16.0 + 0.182586 * r + 0.614231 * g + 0.062007 * b),
        clampByte(128.0 - 0.100644 * r - 0.338572 * g + 0.439216 * b),
        clampByte(128.0 + 0.439216 * r - 0.398942 * g - 0.040274 * b)};
}

bool checkedImageBytes(uint32_t stride, uint32_t height, uint64_t &bytes)
{
    bytes = static_cast<uint64_t>(stride) * height;
    return height == 0 || bytes / height == stride;
}

bool validAscii(const char *text, uint32_t length)
{
    if (!text || length == 0 || length > GVFG_OSD_MAX_TEXT_CHARACTERS)
        return false;
    for (uint32_t i = 0; i < length; ++i)
    {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        if (c < 0x20 || c > 0x7e)
            return false;
    }
    return true;
}

std::wstring widenAscii(const char *text, uint32_t length)
{
    std::wstring result;
    result.reserve(length);
    for (uint32_t i = 0; i < length; ++i)
        result.push_back(static_cast<wchar_t>(static_cast<unsigned char>(text[i])));
    return result;
}

bool utf8FontName(const char *name, std::wstring &wide)
{
    if (!name || !*name)
        return false;
    // Bound input scans and reject malformed UTF-8 rather than substitute.
    const size_t length = strnlen_s(name, 4096);
    if (length == 4096)
        return false;
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                         name, static_cast<int>(length), nullptr, 0);
    if (count <= 0)
        return false;
    wide.resize(count);
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name,
                               static_cast<int>(length), wide.data(), count) == count;
}

gvfg_osd_status_t createTextLayout(OsdContext &context, const char *text,
                                   uint32_t textLength, uint32_t fontSizePx, const char *fontFamily,
                                   MeasuredTextLayout &result)
{
    if (!validAscii(text, textLength) || fontSizePx == 0)
        return GVFG_OSD_EINVAL;

    std::wstring wideFamily;
    if (!utf8FontName(fontFamily, wideFamily))
        return GVFG_OSD_EINVAL;

    // measure() and render() share the most recent successful layout.
    // Position, color and output format do not affect text layout.
    if (context.cachedLayout.layout && context.cachedFontSizePx == fontSizePx &&
        context.cachedFontFamily == fontFamily &&
        context.cachedText.size() == textLength &&
        context.cachedText.compare(0, textLength, text, textLength) == 0)
    {
        result = context.cachedLayout;
        return GVFG_OSD_OK;
    }
    std::string cacheKey(text, textLength);

    ComPtr<IDWriteFontCollection> fonts;
    HRESULT hr = context.dwrite->GetSystemFontCollection(&fonts, TRUE);
    if (FAILED(hr))
        return GVFG_OSD_ERENDER;
    UINT32 familyIndex = 0;
    BOOL exists = FALSE;
    if (FAILED(fonts->FindFamilyName(wideFamily.c_str(), &familyIndex, &exists)))
        return GVFG_OSD_ERENDER;
    if (!exists)
        return GVFG_OSD_EINVAL;
    ComPtr<IDWriteTextFormat> format;
    hr = context.dwrite->CreateTextFormat(
        wideFamily.c_str(), fonts.Get(), DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        static_cast<float>(fontSizePx), L"en-us", &format);
    if (FAILED(hr) ||
        FAILED(format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP)) ||
        FAILED(format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING)) ||
        FAILED(format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR)))
        return GVFG_OSD_ERENDER;

    const std::wstring wideText = widenAscii(text, textLength);
    hr = context.dwrite->CreateTextLayout(
        wideText.c_str(), textLength, format.Get(), 1.0f, 1.0f, &result.layout);
    if (FAILED(hr))
        return GVFG_OSD_ERENDER;

    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(result.layout->GetMetrics(&metrics)) ||
        !std::isfinite(metrics.widthIncludingTrailingWhitespace) ||
        !std::isfinite(metrics.height))
        return GVFG_OSD_ERENDER;
    // Tighten the logical box before requesting overhangs: they are relative
    // to the layout box, not directly to metrics.width or metrics.height.
    const float layoutWidth = (std::max)(1.0f, metrics.widthIncludingTrailingWhitespace);
    const float layoutHeight = (std::max)(1.0f, metrics.height);
    if (FAILED(result.layout->SetMaxWidth(layoutWidth)) ||
        FAILED(result.layout->SetMaxHeight(layoutHeight)) ||
        FAILED(result.layout->GetMetrics(&metrics)))
        return GVFG_OSD_ERENDER;
    DWRITE_OVERHANG_METRICS overhang{};
    if (FAILED(result.layout->GetOverhangMetrics(&overhang)) ||
        !std::isfinite(metrics.left) || !std::isfinite(metrics.top) ||
        !std::isfinite(metrics.widthIncludingTrailingWhitespace) ||
        !std::isfinite(metrics.height) ||
        !std::isfinite(overhang.left) || !std::isfinite(overhang.top) ||
        !std::isfinite(overhang.right) || !std::isfinite(overhang.bottom))
        return GVFG_OSD_ERENDER;

    // Include logical spacing and glyph ink, then round outward and reserve
    // one pixel per edge for rasterization/grid-fitting differences.
    const double left = std::floor((std::min)(
        (std::min)(0.0, static_cast<double>(metrics.left)),
        -static_cast<double>(overhang.left))) - 1.0;
    const double top = std::floor((std::min)(
        (std::min)(0.0, static_cast<double>(metrics.top)),
        -static_cast<double>(overhang.top))) - 1.0;
    const double right = std::ceil((std::max)(
        (std::max)(static_cast<double>(layoutWidth),
                   static_cast<double>(metrics.left) + metrics.widthIncludingTrailingWhitespace),
        static_cast<double>(layoutWidth) + overhang.right)) + 1.0;
    const double bottom = std::ceil((std::max)(
        (std::max)(static_cast<double>(layoutHeight),
                   static_cast<double>(metrics.top) + metrics.height),
        static_cast<double>(layoutHeight) + overhang.bottom)) + 1.0;
    const double width = right - left;
    const double height = bottom - top;
    if (!std::isfinite(width) || !std::isfinite(height) ||
        width <= 0 || height <= 0 ||
        width > (std::numeric_limits<uint32_t>::max)() ||
        height > (std::numeric_limits<uint32_t>::max)())
        return GVFG_OSD_EINVAL;

    result.width = static_cast<uint32_t>(width);
    result.height = static_cast<uint32_t>(height);
    result.drawOffsetX = static_cast<float>(-left);
    result.drawOffsetY = static_cast<float>(-top);
    context.cachedFontFamily = fontFamily;
    context.cachedText.swap(cacheKey);
    context.cachedFontSizePx = fontSizePx;
    context.cachedLayout = result;
    return GVFG_OSD_OK;
}

gvfg_osd_status_t renderBitmap(OsdContext &context,
                               const gvfg_osd_config_t &config,
                               uint8_t *destination,
                               uint32_t destinationStride,
                               bool bgra = false)
{
    MeasuredTextLayout textLayout;
    const gvfg_osd_status_t layoutStatus = createTextLayout(
        context, config.text, config.text_length, config.font_size_px, config.font_family, textLayout);
    if (layoutStatus != GVFG_OSD_OK)
        return layoutStatus;
    if (textLayout.width > config.width || textLayout.height > config.height)
        return GVFG_OSD_EINVAL;
    const int64_t x = std::clamp<int64_t>(config.x, 0, config.width - textLayout.width);
    const int64_t y = std::clamp<int64_t>(config.y, 0, config.height - textLayout.height);

    ComPtr<IWICBitmap> bitmap;
    HRESULT hr = context.wic->CreateBitmap(config.width, config.height,
                                            bgra ? GUID_WICPixelFormat32bppPBGRA : GUID_WICPixelFormat8bppAlpha,
                                            WICBitmapCacheOnLoad, &bitmap);
    if (FAILED(hr))
        return GVFG_OSD_ERENDER;

    D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(bgra ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_A8_UNORM,
                         D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f, 96.0f);
    ComPtr<ID2D1RenderTarget> target;
    hr = context.d2d->CreateWicBitmapRenderTarget(bitmap.Get(), properties, &target);
    if (FAILED(hr))
        return GVFG_OSD_ERENDER;

    ComPtr<ID2D1SolidColorBrush> brush;
    hr = target->CreateSolidColorBrush(
        D2D1::ColorF(bgra ? (config.color_rgb & 0xffffffu) : 0xffffffu, 1.0f), &brush);
    if (FAILED(hr))
        return GVFG_OSD_ERENDER;

    target->BeginDraw();
    target->Clear(D2D1::ColorF(0.0f, 0.0f));
    target->DrawTextLayout(
        D2D1::Point2F(static_cast<float>(x) + textLayout.drawOffsetX,
                      static_cast<float>(y) + textLayout.drawOffsetY),
        textLayout.layout.Get(), brush.Get(), D2D1_DRAW_TEXT_OPTIONS_NONE);
    hr = target->EndDraw();
    if (FAILED(hr))
        return GVFG_OSD_ERENDER;

    WICRect lockRect{0, 0, static_cast<INT>(config.width), static_cast<INT>(config.height)};
    ComPtr<IWICBitmapLock> lock;
    hr = bitmap->Lock(&lockRect, WICBitmapLockRead, &lock);
    if (FAILED(hr))
        return GVFG_OSD_ERENDER;

    UINT sourceStride = 0;
    UINT sourceSize = 0;
    BYTE *source = nullptr;
    if (FAILED(lock->GetStride(&sourceStride)) ||
        FAILED(lock->GetDataPointer(&sourceSize, &source)) || !source)
        return GVFG_OSD_ERENDER;

    const uint32_t rowBytes = config.width * (bgra ? 4u : 1u);
    if (sourceStride < rowBytes ||
        static_cast<uint64_t>(sourceStride) * (config.height - 1u) + rowBytes > sourceSize)
        return GVFG_OSD_ERENDER;
    for (uint32_t y = 0; y < config.height; ++y)
    {
        const uint8_t *sourceRow = source + static_cast<size_t>(y) * sourceStride;
        uint8_t *destinationRow = destination + static_cast<size_t>(y) * destinationStride;
        // Copy native WIC pixels without changing channels or alpha.
        std::memcpy(destinationRow, sourceRow, rowBytes);
    }
    return GVFG_OSD_OK;
}

void writeYuy2(const gvfg_osd_config_t &config,
               const gvfg_osd_output_t &output,
               const Yuv8 color)
{
    auto *base = static_cast<uint8_t *>(output.yuv_data);
    const auto *mask = static_cast<const uint8_t *>(output.mask_data);
    constexpr Yuv8 black{16, 128, 128};
    for (uint32_t y = 0; y < config.height; ++y)
    {
        uint8_t *row = base + static_cast<size_t>(y) * output.yuv_stride;
        const uint8_t *maskRow = mask + static_cast<size_t>(y) * output.mask_stride;
        for (uint32_t x = 0; x < config.width; x += 2)
        {
            const bool first = maskRow[x] != 0;
            const bool second = maskRow[x + 1] != 0;
            row[x * 2u + 0u] = first ? color.y : black.y;
            row[x * 2u + 1u] = (first || second) ? color.u : black.u;
            row[x * 2u + 2u] = second ? color.y : black.y;
            row[x * 2u + 3u] = (first || second) ? color.v : black.v;
        }
    }
}

void writeY210(const gvfg_osd_config_t &config,
               const gvfg_osd_output_t &output,
               const Yuv8 color)
{
    auto *base = static_cast<uint8_t *>(output.yuv_data);
    const auto *mask = static_cast<const uint8_t *>(output.mask_data);
    const uint16_t blackY = static_cast<uint16_t>(16u * 4u) << 6u;
    const uint16_t blackC = static_cast<uint16_t>(128u * 4u) << 6u;
    const uint16_t colorY = static_cast<uint16_t>(color.y * 4u) << 6u;
    const uint16_t colorU = static_cast<uint16_t>(color.u * 4u) << 6u;
    const uint16_t colorV = static_cast<uint16_t>(color.v * 4u) << 6u;
    for (uint32_t y = 0; y < config.height; ++y)
    {
        auto *row = reinterpret_cast<uint16_t *>(base + static_cast<size_t>(y) * output.yuv_stride);
        const uint8_t *maskRow = mask + static_cast<size_t>(y) * output.mask_stride;
        for (uint32_t x = 0; x < config.width; x += 2)
        {
            const bool first = maskRow[x] != 0;
            const bool second = maskRow[x + 1] != 0;
            row[x * 2u + 0u] = first ? colorY : blackY;
            row[x * 2u + 1u] = (first || second) ? colorU : blackC;
            row[x * 2u + 2u] = second ? colorY : blackY;
            row[x * 2u + 3u] = (first || second) ? colorV : blackC;
        }
    }
}
} // namespace

extern "C"
{
gvfg_osd_status_t gvfg_osd_create(gvfg_osd_handle *out_handle)
{
    if (!out_handle)
        return GVFG_OSD_EINVAL;
    *out_handle = nullptr;

    auto *context = new (std::nothrow) OsdContext();
    if (!context)
        return GVFG_OSD_ENOMEM;

    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
    {
        delete context;
        return GVFG_OSD_ERENDER;
    }
    context->ownsComInitialization = SUCCEEDED(hr);
    hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                          IID_PPV_ARGS(&context->wic));
    if (SUCCEEDED(hr))
        hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_MULTI_THREADED,
                               context->d2d.ReleaseAndGetAddressOf());
    if (SUCCEEDED(hr))
        hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,
                                 __uuidof(IDWriteFactory),
                                 reinterpret_cast<IUnknown **>(
                                     context->dwrite.ReleaseAndGetAddressOf()));
    if (FAILED(hr))
    {
        delete context;
        return GVFG_OSD_ERENDER;
    }

    *out_handle = context;
    return GVFG_OSD_OK;
}

void gvfg_osd_destroy(gvfg_osd_handle handle)
{
    delete static_cast<OsdContext *>(handle);
}

gvfg_osd_status_t gvfg_osd_measure(gvfg_osd_handle handle,
                                   const char *text, uint32_t text_length,
                                   uint32_t font_size_px,
                                   const char *font_family,
                                   uint32_t *out_width, uint32_t *out_height)
{
    if (out_width)
        *out_width = 0;
    if (out_height)
        *out_height = 0;
    if (!handle || !out_width || !out_height ||
        !validAscii(text, text_length) || font_size_px == 0)
        return GVFG_OSD_EINVAL;
    try
    {
        MeasuredTextLayout layout;
        const gvfg_osd_status_t status = createTextLayout(
            *static_cast<OsdContext *>(handle), text, text_length, font_size_px, font_family, layout);
        if (status != GVFG_OSD_OK)
            return status;
        *out_width = layout.width;
        *out_height = layout.height;
        return GVFG_OSD_OK;
    }
    catch (const std::bad_alloc &)
    {
        return GVFG_OSD_ENOMEM;
    }
    catch (...)
    {
        return GVFG_OSD_ERENDER;
    }
}

gvfg_osd_status_t gvfg_osd_get_fonts(uint32_t *out_count, const char *const **out_names)
{
    if (!out_count || !out_names)
        return GVFG_OSD_EINVAL;
    *out_count = 0;
    *out_names = nullptr;
    static std::mutex mutex;
    static std::vector<std::string> names;
    static std::vector<const char *> pointers;
    std::lock_guard<std::mutex> lock(mutex);
    names.clear();
    pointers.clear();
    try
    {
        ComPtr<IDWriteFactory> factory;
        if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown **>(factory.GetAddressOf()))))
            return GVFG_OSD_ERENDER;
        ComPtr<IDWriteFontCollection> fonts;
        if (FAILED(factory->GetSystemFontCollection(&fonts, TRUE)))
            return GVFG_OSD_ERENDER;
        wchar_t locale[LOCALE_NAME_MAX_LENGTH] = L"en-us";
        GetUserDefaultLocaleName(locale, LOCALE_NAME_MAX_LENGTH);
        for (UINT32 i = 0; i < fonts->GetFontFamilyCount(); ++i)
        {
            ComPtr<IDWriteFontFamily> family;
            ComPtr<IDWriteLocalizedStrings> localized;
            if (FAILED(fonts->GetFontFamily(i, &family)) ||
                FAILED(family->GetFamilyNames(&localized)))
                return GVFG_OSD_ERENDER;
            UINT32 index = 0;
            BOOL exists = FALSE;
            if (FAILED(localized->FindLocaleName(locale, &index, &exists)))
                return GVFG_OSD_ERENDER;
            if (!exists && FAILED(localized->FindLocaleName(L"en-us", &index, &exists)))
                return GVFG_OSD_ERENDER;
            if (!exists)
                index = 0;
            UINT32 length = 0;
            if (FAILED(localized->GetStringLength(index, &length)))
                return GVFG_OSD_ERENDER;
            std::wstring wide(length + 1, L'\0');
            if (FAILED(localized->GetString(index, wide.data(), length + 1)))
                return GVFG_OSD_ERENDER;
            // Verify that the family can be used by this renderer.
            ComPtr<IDWriteTextFormat> format;
            if (FAILED(factory->CreateTextFormat(wide.c_str(), fonts.Get(),
                    DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL, 48.0f, L"en-us", &format)))
                continue;
            const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                wide.data(), static_cast<int>(length), nullptr, 0, nullptr, nullptr);
            if (bytes <= 0)
                continue;
            std::string name(bytes, '\0');
            if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(),
                    static_cast<int>(length), name.data(), bytes, nullptr, nullptr) != bytes)
                return GVFG_OSD_ERENDER;
            names.push_back(std::move(name));
        }
        std::sort(names.begin(), names.end());
        names.erase(std::unique(names.begin(), names.end()), names.end());
        pointers.reserve(names.size());
        for (const auto &name : names)
            pointers.push_back(name.c_str());
        *out_count = static_cast<uint32_t>(pointers.size());
        *out_names = pointers.empty() ? nullptr : pointers.data();
        return GVFG_OSD_OK;
    }
    catch (const std::bad_alloc &) { return GVFG_OSD_ENOMEM; }
    catch (...) { return GVFG_OSD_ERENDER; }
}

gvfg_osd_status_t gvfg_osd_render(gvfg_osd_handle handle,
                                  const gvfg_osd_config_t *config,
                                  const gvfg_osd_output_t *output)
{
    if (!handle || !config || !output ||
        config->struct_size != sizeof(gvfg_osd_config_t) ||
        output->struct_size != sizeof(gvfg_osd_output_t) ||
        !validAscii(config->text, config->text_length) ||
        config->width == 0 || config->height == 0 || (config->width & 1u) != 0 ||
        config->width > static_cast<uint32_t>((std::numeric_limits<INT>::max)()) ||
        config->height > static_cast<uint32_t>((std::numeric_limits<INT>::max)()) ||
        config->font_size_px == 0 || !output->yuv_data || !output->mask_data)
        return GVFG_OSD_EINVAL;

    uint64_t minimumYuvStride = 0;
    if (config->pixel_format == GVFG_OSD_PIXFMT_YUY2)
        minimumYuvStride = static_cast<uint64_t>(config->width) * 2u;
    else if (config->pixel_format == GVFG_OSD_PIXFMT_Y210)
        minimumYuvStride = static_cast<uint64_t>(config->width) * 4u;
    else
        return GVFG_OSD_EINVAL;

    if (output->yuv_stride < minimumYuvStride || output->mask_stride < config->width)
        return GVFG_OSD_EINVAL;

    uint64_t requiredYuv = 0;
    uint64_t requiredMask = 0;
    if (!checkedImageBytes(output->yuv_stride, config->height, requiredYuv) ||
        !checkedImageBytes(output->mask_stride, config->height, requiredMask) ||
        output->yuv_size < requiredYuv || output->mask_size < requiredMask ||
        requiredYuv > (std::numeric_limits<size_t>::max)() ||
        requiredMask > (std::numeric_limits<size_t>::max)())
        return GVFG_OSD_EINVAL;

    try
    {
        std::memset(output->mask_data, 0, static_cast<size_t>(requiredMask));
        const gvfg_osd_status_t maskStatus = renderBitmap(
            *static_cast<OsdContext *>(handle), *config,
            static_cast<uint8_t *>(output->mask_data), output->mask_stride);
        if (maskStatus != GVFG_OSD_OK)
            return maskStatus;

        const Yuv8 color = rgbToBt709Limited(config->color_rgb);
        if (config->pixel_format == GVFG_OSD_PIXFMT_YUY2)
            writeYuy2(*config, *output, color);
        else
            writeY210(*config, *output, color);
        return GVFG_OSD_OK;
    }
    catch (const std::bad_alloc &)
    {
        return GVFG_OSD_ENOMEM;
    }
    catch (...)
    {
        return GVFG_OSD_ERENDER;
    }
}

gvfg_osd_status_t gvfg_osd_render_bgra(gvfg_osd_handle handle,
                                      const gvfg_osd_config_t *config,
                                      void *data, uint64_t data_size, uint32_t stride)
{
    if (!handle || !config || !data ||
        config->struct_size != sizeof(gvfg_osd_config_t) ||
        !validAscii(config->text, config->text_length) || config->font_size_px == 0 ||
        config->width == 0 || config->height == 0 ||
        config->width > static_cast<uint32_t>((std::numeric_limits<INT>::max)()) ||
        config->height > static_cast<uint32_t>((std::numeric_limits<INT>::max)()) ||
        static_cast<uint64_t>(config->width) * 4u > stride)
        return GVFG_OSD_EINVAL;
    uint64_t bytes = 0;
    if (!checkedImageBytes(stride, config->height, bytes) || data_size < bytes ||
        bytes > (std::numeric_limits<UINT>::max)() ||
        bytes > (std::numeric_limits<size_t>::max)())
        return GVFG_OSD_EINVAL;
    try
    {
        std::memset(data, 0, static_cast<size_t>(bytes));
        return renderBitmap(*static_cast<OsdContext *>(handle), *config,
                          static_cast<uint8_t *>(data), stride, true);
    }
    catch (const std::bad_alloc &) { return GVFG_OSD_ENOMEM; }
    catch (...) { return GVFG_OSD_ERENDER; }
}

const char *gvfg_osd_strerror(gvfg_osd_status_t status)
{
    switch (status)
    {
    case GVFG_OSD_OK: return "success";
    case GVFG_OSD_EINVAL: return "invalid argument";
    case GVFG_OSD_ENOMEM: return "out of memory";
    case GVFG_OSD_ERENDER: return "text rendering failed";
    default: return "unknown gvfg_osd status";
    }
}
}
