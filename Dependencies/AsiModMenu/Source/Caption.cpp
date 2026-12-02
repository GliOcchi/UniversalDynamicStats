#include "Caption.hpp"
#include "AsiModMenu.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cwchar>
#include <mutex>
#include <string>
#include <string_view>

namespace asi_menu::caption {
namespace {
constexpr std::uint32_t longestCaptionMs = 30000;
constexpr LONG horizontalPadding = 14;
constexpr LONG verticalPadding = 7;
constexpr unsigned backdropAlpha = 183;

struct Submission {
    std::array<wchar_t, captionLimit + 1> text{};
    std::size_t length{};
    std::uint64_t revision{};
    std::uint64_t expires{};
};

std::mutex stateMutex;
Submission source;
std::uint64_t preparedRevision{};
std::atomic<std::uint64_t> currentRevision{};
std::atomic<std::uint64_t> expires{};
std::atomic<std::shared_ptr<const Pixels>> readyPixels;

bool tag(const std::wstring_view markup, const std::wstring_view name) noexcept {
    return markup.size() >= name.size() &&
        _wcsnicmp(markup.data(), name.data(), name.size()) == 0 &&
        (markup.size() == name.size() || markup[name.size()] == L' ' || markup[name.size()] == L'/');
}

std::wstring plainText(std::wstring_view input) {
    std::wstring result;
    result.reserve(input.size());
    for (std::size_t index = 0; index < input.size(); ++index) {
        const wchar_t unit = input[index];
        if (unit == L'<') {
            const auto end = input.find(L'>', index + 1);
            if (end != std::wstring_view::npos) {
                auto markup = input.substr(index + 1, end - index - 1);
                if (!markup.empty() && markup.front() == L'/') markup.remove_prefix(1);
                if (tag(markup, L"br") || tag(markup, L"p")) {
                    if (!result.empty() && result.back() != L'\n') result.push_back(L'\n');
                    index = end;
                    continue;
                }
                if (tag(markup, L"font") || tag(markup, L"b") || tag(markup, L"i") || tag(markup, L"u")) {
                    index = end;
                    continue;
                }
            }
        }
        if (unit == L'\r') continue;
        if (unit == L'\n' || unit == L'\t') {
            result.push_back(unit == L'\t' ? L' ' : unit);
            continue;
        }
        if (unit < 32 || unit == 127) continue;
        if (unit >= 0xd800 && unit <= 0xdbff) {
            if (index + 1 < input.size() && input[index + 1] >= 0xdc00 && input[index + 1] <= 0xdfff) {
                result.push_back(unit);
                result.push_back(input[++index]);
            } else result.push_back(L'\ufffd');
        } else result.push_back(unit >= 0xdc00 && unit <= 0xdfff ? L'\ufffd' : unit);
    }
    const auto first = result.find_first_not_of(L" \n");
    if (first == std::wstring::npos) return {};
    return result.substr(first, result.find_last_not_of(L" \n") - first + 1);
}

class TextMask {
    HDC dc_ = CreateCompatibleDC(nullptr);
    HBITMAP bitmap_{};
    HFONT font_{};
    HGDIOBJ oldBitmap_{};
    HGDIOBJ oldFont_{};
    std::uint8_t* pixels_{};

public:
    TextMask() {
        if (!dc_) return;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        void* data{};
        bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &data, nullptr, 0);
        if (!bitmap_ || !data) return;
        oldBitmap_ = SelectObject(dc_, bitmap_);
        if (!oldBitmap_ || oldBitmap_ == HGDI_ERROR) return;
        pixels_ = static_cast<std::uint8_t*>(data);
        std::fill_n(pixels_, width * height * 4, std::uint8_t{});
        font_ = CreateFontW(-23, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
        if (font_) oldFont_ = SelectObject(dc_, font_);
        SetBkMode(dc_, TRANSPARENT);
        SetTextColor(dc_, RGB(255, 255, 255));
    }

    ~TextMask() {
        if (oldFont_ && oldFont_ != HGDI_ERROR) SelectObject(dc_, oldFont_);
        if (font_) DeleteObject(font_);
        if (oldBitmap_ && oldBitmap_ != HGDI_ERROR) SelectObject(dc_, oldBitmap_);
        if (bitmap_) DeleteObject(bitmap_);
        if (dc_) DeleteDC(dc_);
    }

    TextMask(const TextMask&) = delete;
    TextMask& operator=(const TextMask&) = delete;

    bool paint(const std::wstring& text, RECT& box) const {
        if (!pixels_) return false;
        constexpr auto flags = DT_NOPREFIX | DT_WORDBREAK | DT_EDITCONTROL;
        RECT measured{0, 0, width - 2 * horizontalPadding, 0};
        const auto length = static_cast<int>(text.size());
        if (!DrawTextW(dc_, text.data(), length, &measured, flags | DT_CALCRECT)) return false;
        const LONG boxWidth = (std::min)(static_cast<LONG>(width), measured.right + 2 * horizontalPadding + 2);
        const LONG boxHeight = (std::min)(static_cast<LONG>(height), measured.bottom + 2 * verticalPadding);
        box = {(width - boxWidth) / 2, 0, (width - boxWidth) / 2 + boxWidth, boxHeight};
        RECT textRect{box.left + horizontalPadding, verticalPadding,
            box.right - horizontalPadding, box.bottom - verticalPadding};
        if (textRect.left >= textRect.right || textRect.top >= textRect.bottom) return false;
        if (!DrawTextW(dc_, text.data(), length, &textRect, flags | DT_CENTER | DT_END_ELLIPSIS)) return false;
        return GdiFlush() != FALSE;
    }

    [[nodiscard]] unsigned coverage(std::size_t offset) const { return pixels_[offset]; }
};

std::shared_ptr<Pixels> rasterize(const Submission& submission) {
    const auto text = plainText({submission.text.data(), submission.length});
    if (text.empty()) return {};
    TextMask mask;
    RECT box{};
    if (!mask.paint(text, box)) return {};

    auto result = std::make_shared<Pixels>();
    result->revision = submission.revision;
    for (LONG y = box.top; y < box.bottom; ++y) {
        for (LONG x = box.left; x < box.right; ++x) {
            const auto offset = static_cast<std::size_t>(y * width + x) * 4;
            const unsigned coverage = mask.coverage(offset);
            const unsigned alpha = coverage + (backdropAlpha * (255 - coverage) + 127) / 255;
            const auto gray = static_cast<std::uint8_t>((coverage * 255 + alpha / 2) / alpha);
            auto* destination = result->bytes.data() + offset;
            destination[0] = destination[1] = destination[2] = gray;
            destination[3] = static_cast<std::uint8_t>(alpha);
        }
    }
    return result;
}
}

void submit(const wchar_t* text, std::uint32_t length, std::uint32_t milliseconds) noexcept {
    try {
        const std::lock_guard lock(stateMutex);
        source.length = 0;
        if (text && milliseconds) {
            const auto limit = (std::min)(length, captionLimit);
            while (source.length < limit && text[source.length]) {
                source.text[source.length] = text[source.length];
                ++source.length;
            }
        }
        source.expires = source.length
            ? GetTickCount64() + (std::min)(milliseconds, longestCaptionMs) : 0;
        currentRevision.store(++source.revision, std::memory_order_release);
        expires.store(source.expires, std::memory_order_release);
    } catch (...) {
        // Subtitle presentation must never propagate an exception to a gameplay hook.
    }
}

bool pending() noexcept {
    const auto deadline = expires.load(std::memory_order_acquire);
    return deadline != 0 && GetTickCount64() < deadline;
}

void prepare() noexcept {
    try {
        Submission snapshot;
        {
            const std::lock_guard lock(stateMutex);
            if (!source.expires || GetTickCount64() >= source.expires) {
                if (readyPixels.load(std::memory_order_relaxed)) readyPixels.store({});
                return;
            }
            if (source.revision == preparedRevision) return;
            snapshot = source;
            preparedRevision = source.revision;
        }
        auto result = rasterize(snapshot);
        const std::lock_guard lock(stateMutex);
        if (source.revision == snapshot.revision && GetTickCount64() < source.expires)
            readyPixels.store(std::move(result), std::memory_order_release);
    } catch (...) {
        // Rendering failure leaves the original game subtitles usable.
    }
}

std::shared_ptr<const Pixels> frame() noexcept {
    if (!pending()) return {};
    auto result = readyPixels.load(std::memory_order_acquire);
    if (!result || currentRevision.load(std::memory_order_acquire) != result->revision) return {};
    return result;
}
}
