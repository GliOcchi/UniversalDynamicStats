#include <windows.h>
#include "EmbeddedMenu.hpp"
#include "ModMenuCatalog.hpp"
#include "ModMenuNavigation.hpp"
#include "Caption.hpp"
#include "InGameSettingsVertex.generated.h"
#include "InGameSettingsPixel.generated.h"
#include <SPI.h>
#include <cwctype>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <windowsx.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <cwchar>
#include <memory>
#include <mutex>
#include <string>
#include <type_traits>

namespace uds {
namespace {
using Microsoft::WRL::ComPtr;
struct Palette {
    COLORREF border, background, header, divider, selection, row, text, accent, hint;
};
constexpr Palette le1Colors{RGB(69, 147, 193), RGB(8, 19, 36), RGB(19, 53, 77), RGB(49, 110, 152),
    RGB(33, 84, 113), RGB(18, 45, 67), RGB(224, 241, 255), RGB(105, 224, 247), RGB(158, 198, 220)};
constexpr Palette le2Colors{RGB(169, 103, 51), RGB(29, 18, 13), RGB(58, 32, 18), RGB(121, 68, 35),
    RGB(88, 47, 24), RGB(48, 30, 21), RGB(246, 235, 225), RGB(255, 177, 100), RGB(216, 180, 151)};
constexpr Palette le3Colors{RGB(63, 131, 179), RGB(9, 20, 43), RGB(14, 35, 67), RGB(52, 113, 153),
    RGB(27, 67, 102), RGB(18, 42, 73), RGB(223, 245, 255), RGB(92, 207, 241), RGB(145, 190, 215)};
Palette colors = le1Colors;
constexpr int firstRowY = 45, rowHeight = 34, panelWidth = 372;
constexpr int footerInset = 13, footerFontHeight = -15, footerHeight = 60;
constexpr int panelHeight = firstRowY + rowHeight * asi_menu::shownRows + footerHeight;
constexpr int settingsPage = -2;
constexpr const wchar_t* settingLabels[]{
    L"Open / close menu", L"Move selection", L"Select / change", L"Back", L"Close"
};
constexpr int headerIconSize = 24;
constexpr int headerIconX = panelWidth - headerIconSize - 11;
constexpr RECT headerTitleArea{13, 2, headerIconX - 4, 37};
constexpr int providerTitleRight = panelWidth - 36;
using Present = HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1 = HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using CreateSwapChain = HRESULT (STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
using CreateSwapChainForHwnd = HRESULT (STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, HWND,
    const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);

enum class Action { None, Close, Back, Rebind };

struct Menu {
    HWND game{};
    std::vector<MenuProvider> providers;
    asi_menu::Navigation nav;
    unsigned values{}, shortcut{VK_F11}, requestedShortcut{};
    bool visible{}, drawn{}, saving{}, error{}, capturing{}, shortcutArmed{};
    Action action{};
    SIZE frame{};

    const MenuProvider* provider() const {
        return nav.page >= 0 && static_cast<size_t>(nav.page) < providers.size() ? &providers[nav.page] : nullptr;
    }
    bool settings() const { return nav.page == settingsPage; }
    int rowCount() const {
        if (settings()) return ARRAYSIZE(settingLabels);
        if (const auto* page = provider()) return static_cast<int>(page->data.count) + 1;
        return static_cast<int>(providers.size()) + 1;
    }
    int pageHeight() const {
        return firstRowY + rowHeight * (std::min)(rowCount(), asi_menu::shownRows) + footerHeight;
    }
    void back() {
        if (settings()) {
            nav.page = -1;
            nav.selected = static_cast<int>(providers.size());
        } else nav.back();
    }
    void showProvider(int index) {
        nav.enter(index);
        values = provider()->data.values;
        error = false;
    }
    void closeOrBack(Action next) { action = next; }
};

struct PanelBounds {
    float left, top, width, height;
};

PanelBounds panelBounds(float width, float height) noexcept {
    const float scale = (std::min)({width / 700.0f, height / (panelHeight + 48.0f),
        (std::max)(0.75f, height / 1080.0f)});
    return {24 * scale, 24 * scale, panelWidth * scale, panelHeight * scale};
}

struct Bitmap {
    HDC dc{};
    HBITMAP surface{};
    HGDIOBJ previous{};
    void* pixels{};

    Bitmap() {
        dc = CreateCompatibleDC(nullptr);
        if (!dc) return;
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = panelWidth;
        info.bmiHeader.biHeight = -panelHeight;
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        surface = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
        if (surface) previous = SelectObject(dc, surface);
    }
    ~Bitmap() {
        if (previous) SelectObject(dc, previous);
        if (surface) DeleteObject(surface);
        if (dc) DeleteDC(dc);
    }
    Bitmap(const Bitmap&) = delete;
    Bitmap& operator=(const Bitmap&) = delete;
};

void fill(HDC dc, RECT area, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void label(HDC dc, const wchar_t* text, RECT area, COLORREF color, UINT flags = DT_LEFT) {
    SetTextColor(dc, color);
    DrawTextW(dc, text, -1, &area, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | flags);
}

bool fitsLabel(HDC dc, const wchar_t* text, RECT area) {
    SIZE size{};
    return GetTextExtentPoint32W(dc, text, static_cast<int>(std::wcslen(text)), &size)
        && size.cx <= area.right - area.left;
}

void providerLabel(HDC dc, const wchar_t* text, RECT area, HFONT compact) {
    const auto previous = compact && !fitsLabel(dc, text, area) ? SelectObject(dc, compact) : nullptr;
    label(dc, text, area, colors.text, DT_END_ELLIPSIS);
    if (previous) SelectObject(dc, previous);
}

HICON gameHeaderIcon() {
    // All three game executables use icon group 103 for their distinct application icon.
    constexpr int gameIconResource = 103;
    static const std::unique_ptr<std::remove_pointer_t<HICON>, decltype(&DestroyIcon)> icon(
        static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(gameIconResource),
            IMAGE_ICON, headerIconSize, headerIconSize, LR_DEFAULTCOLOR)), DestroyIcon);
    return icon.get();
}

bool isKeyboardKey(unsigned key) {
    return key >= VK_BACK && key < 0xff && key != VK_PACKET;
}

void shortcutName(unsigned key, wchar_t (&name)[40]) {
    if (key >= VK_F1 && key <= VK_F24) {
        swprintf_s(name, L"F%u", key - VK_F1 + 1);
    } else if (key == VK_SNAPSHOT) {
        wcscpy_s(name, L"Print Screen");
    } else {
        const auto scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC_EX);
        // Windows can return the keypad scan code without the E0 prefix for these keys.
        const bool navigationKey = (key >= VK_PRIOR && key <= VK_DOWN) || key == VK_INSERT || key == VK_DELETE;
        const bool extended = navigationKey || (scan & 0xff00) != 0;
        const auto location = static_cast<LONG>(((scan & 0xff) << 16) | (extended ? 1u << 24 : 0));
        if (!scan || !GetKeyNameTextW(location, name, ARRAYSIZE(name)))
            swprintf_s(name, L"Key %02X", key);
    }
}

const wchar_t* selectedDescription(const Menu& menu) {
    if (menu.error) return L"Could not save settings.";
    const auto row = menu.nav.selected;
    if (menu.settings()) {
        switch (row) {
        case 0: return menu.capturing ? L"Press a key. Right-click or click this row again to cancel."
                                      : L"Select this row and press the key you want to open and close the menu.";
        case 1: return L"Up / Down or NumPad 8 / 2 move between options.";
        case 2: return L"Enter or Space activates the selected row. Left / Right changes a switch.";
        case 3: return L"Backspace saves and returns to the list. On the list, it closes the menu.";
        case 4: return L"Esc or the assigned menu key closes the menu. Backspace always returns from a page.";
        }
    }
    if (const auto* page = menu.provider()) {
        if (row >= static_cast<int>(page->data.count)) return L"Save your changes and close the menu.";
        return page->descriptions[row].c_str();
    }
    if (row == static_cast<int>(menu.providers.size())) return L"View the controls or change the menu shortcut.";
    const auto& description = menu.providers[row].description;
    return description.empty() ? L"Open this mod's settings." : description.c_str();
}

void paint(HDC dc, const Menu& menu) {
    const auto pageHeight = menu.pageHeight();
    const auto* provider = menu.provider();
    fill(dc, {0, 0, panelWidth, pageHeight}, colors.border);
    fill(dc, {2, 2, panelWidth - 2, pageHeight - 2}, colors.background);
    fill(dc, {2, 2, panelWidth - 2, 38}, colors.header);
    fill(dc, {2, 37, panelWidth - 2, 38}, colors.divider);
    SetBkMode(dc, TRANSPARENT);
    const auto title = CreateFontW(-22, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    const auto body = CreateFontW(-17, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    const auto footer = CreateFontW(footerFontHeight, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    const auto initial = SelectObject(dc, title ? title : GetStockObject(DEFAULT_GUI_FONT));
    providerLabel(dc, menu.settings() ? L"Settings" : provider ? provider->data.title : L"ASI Mod Settings",
        headerTitleArea, footer);
    if (const auto icon = gameHeaderIcon())
        DrawIconEx(dc, headerIconX, 7, icon, headerIconSize, headerIconSize, 0, nullptr, DI_NORMAL);
    SelectObject(dc, body ? body : GetStockObject(DEFAULT_GUI_FONT));
    const auto first = menu.nav.firstVisible(menu.rowCount());
    const auto last = (std::min)(menu.rowCount(), first + asi_menu::shownRows);
    for (int row = first; row < last; ++row) {
        const long y = firstRowY + rowHeight * (row - first);
        const bool selected = menu.nav.selected == row;
        fill(dc, {8, y, panelWidth - 8, y + 30}, selected ? colors.selection : colors.row);
        if (selected) fill(dc, {8, y, 11, y + 30}, colors.accent);
        const RECT text{17, y, panelWidth - 17, y + 30};
        if (menu.settings()) {
            label(dc, settingLabels[row], text, colors.text);
            if (row == 0) {
                wchar_t key[40]{};
                shortcutName(menu.shortcut, key);
                label(dc, menu.capturing ? L"Press a key…" : key,
                      {184, y, panelWidth - 17, y + 30}, colors.accent, DT_RIGHT | DT_END_ELLIPSIS);
            }
        } else if (!provider) {
            const auto* name = row == static_cast<int>(menu.providers.size())
                ? L"Settings" : menu.providers[row].data.title;
            providerLabel(dc, name, {17, y, providerTitleRight, y + 30}, footer);
            label(dc, L"›", text, colors.accent, DT_RIGHT);
        } else if (row < static_cast<int>(provider->data.count)) {
            label(dc, provider->data.labels[row], {17, y, panelWidth - 62, y + 30}, colors.text, DT_END_ELLIPSIS);
            label(dc, (provider->actions & (1u << row)) ? L">" :
                (menu.values & (1u << row) ? L"ON" : L"OFF"), text, colors.accent, DT_RIGHT);
        } else label(dc, L"Save and close", text, colors.text);
    }
    const auto footerTop = pageHeight - footerHeight;
    fill(dc, {8, footerTop, panelWidth - 8, footerTop + 1}, colors.divider);
    if (footer) SelectObject(dc, footer);
    SetTextColor(dc, menu.error ? RGB(255, 170, 130) : colors.hint);
    RECT description{footerInset, footerTop + 7, panelWidth - footerInset, pageHeight - 5};
    DrawTextW(dc, selectedDescription(menu), -1, &description, DT_WORDBREAK | DT_NOPREFIX);
    SelectObject(dc, initial);
    if (title) DeleteObject(title);
    if (body) DeleteObject(body);
    if (footer) DeleteObject(footer);
    GdiFlush();
}

struct PanelPixels {
    std::array<BYTE, panelWidth * panelHeight * 4> bytes;
    unsigned revision;
};

class Renderer {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> deferred;
    ComPtr<ID3D11DeviceContext1> immediate;
    ComPtr<ID3DDeviceContextState> panelState;
    ComPtr<ID3D11VertexShader> vertex;
    ComPtr<ID3D11PixelShader> pixel;
    ComPtr<ID3D11SamplerState> sampler;
    struct Surface {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> resource;
        uint64_t painted{};
    };
    Surface menuTexture, captionTexture;
    ComPtr<ID3D11BlendState> blend;
    std::mutex drawing;

    bool initializeSurface(ID3D11Device& current, Surface& surface, UINT width, UINT height) {
        D3D11_TEXTURE2D_DESC tex{};
        tex.Width = width;
        tex.Height = height;
        tex.MipLevels = tex.ArraySize = tex.SampleDesc.Count = 1;
        tex.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        tex.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        tex.Usage = D3D11_USAGE_DYNAMIC;
        tex.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        return SUCCEEDED(current.CreateTexture2D(&tex, nullptr, &surface.texture)) &&
            SUCCEEDED(current.CreateShaderResourceView(surface.texture.Get(), nullptr, &surface.resource));
    }

    bool recordPanel(ID3D11DeviceContext& context, ID3D11RenderTargetView* target, Surface& surface,
        const BYTE* bytes, uint64_t revision, unsigned width, unsigned height, const PanelBounds& box) {
        if (surface.painted != revision) {
            D3D11_MAPPED_SUBRESOURCE data{};
            if (FAILED(context.Map(surface.texture.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &data))) return false;
            for (unsigned y = 0; y < height; ++y) {
                std::memcpy(static_cast<BYTE*>(data.pData) + y * data.RowPitch,
                    bytes + y * width * 4, width * 4);
            }
            context.Unmap(surface.texture.Get(), 0);
        }
        const D3D11_VIEWPORT viewport{box.left, box.top, box.width, box.height, 0, 1};
        context.RSSetViewports(1, &viewport);
        context.OMSetRenderTargets(1, &target, nullptr);
        context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context.VSSetShader(vertex.Get(), nullptr, 0);
        context.PSSetShader(pixel.Get(), nullptr, 0);
        context.OMSetBlendState(blend.Get(), nullptr, 0xffffffff);
        context.PSSetShaderResources(0, 1, surface.resource.GetAddressOf());
        context.PSSetSamplers(0, 1, sampler.GetAddressOf());
        context.Draw(4, 0);
        return true;
    }
public:
    bool prepare(ID3D11Device* current) {
        if (FAILED(current->CreateDeferredContext(0, &deferred))) {
            ComPtr<ID3D11Device1> device1;
            if (FAILED(current->QueryInterface(IID_PPV_ARGS(&device1)))) return false;
            const auto featureLevel = current->GetFeatureLevel();
            const UINT contextFlags = (current->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED)
                ? D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED : 0;
            if (FAILED(device1->CreateDeviceContextState(contextFlags, &featureLevel, 1,
                D3D11_SDK_VERSION, __uuidof(ID3D11Device), nullptr, &panelState))) return false;
            device1->GetImmediateContext1(&immediate);
            if (!immediate) return false;
        }
        D3D11_BLEND_DESC blending{};
        auto& target = blending.RenderTarget[0];
        target.BlendEnable = TRUE;
        target.SrcBlend = D3D11_BLEND_SRC_ALPHA;
        target.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        target.BlendOp = target.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        target.SrcBlendAlpha = D3D11_BLEND_ONE;
        target.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        target.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        D3D11_SAMPLER_DESC sampling{};
        sampling.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampling.AddressU = sampling.AddressV = sampling.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampling.ComparisonFunc = D3D11_COMPARISON_NEVER;
        if (FAILED(current->CreateVertexShader(settingsVertex, sizeof(settingsVertex), nullptr, &vertex)) ||
            FAILED(current->CreatePixelShader(settingsPixel, sizeof(settingsPixel), nullptr, &pixel)) ||
            FAILED(current->CreateSamplerState(&sampling, &sampler)) ||
            FAILED(current->CreateBlendState(&blending, &blend)) ||
            !initializeSurface(*current, menuTexture, panelWidth, panelHeight) ||
            !initializeSurface(*current, captionTexture, asi_menu::caption::width, asi_menu::caption::height)) return false;
        device = current;
        return true;
    }

    bool uses(ID3D11Device* current) const { return device.Get() == current; }

    bool draw(ID3D11Texture2D* frame, const BYTE* bytes, uint64_t revision, bool caption, const PanelBounds& box) {
        auto& surface = caption ? captionTexture : menuTexture;
        const unsigned width = caption ? asi_menu::caption::width : panelWidth;
        const unsigned height = caption ? asi_menu::caption::height : panelHeight;
        std::unique_lock access(drawing, std::try_to_lock);
        if (!access) return false;
        ComPtr<ID3D11RenderTargetView> target;
        if (FAILED(device->CreateRenderTargetView(frame, nullptr, &target))) return false;
        if (immediate) {
            ComPtr<ID3DDeviceContextState> previous;
            immediate->SwapDeviceContextState(panelState.Get(), &previous);
            const bool drawn = recordPanel(*immediate.Get(), target.Get(), surface, bytes, revision, width, height, box);
            // Release the back-buffer binding before the panel state is saved.
            immediate->OMSetRenderTargets(0, nullptr, nullptr);
            immediate->SwapDeviceContextState(previous.Get(), nullptr);
            if (!drawn) return false;
        } else {
            if (!recordPanel(*deferred.Get(), target.Get(), surface, bytes, revision, width, height, box)) return false;
            ComPtr<ID3D11CommandList> commands;
            if (FAILED(deferred->FinishCommandList(FALSE, &commands))) return false;
            ComPtr<ID3D11DeviceContext> context;
            device->GetImmediateContext(&context);
            context->ExecuteCommandList(commands.Get(), TRUE);
        }
        surface.painted = revision;
        return true;
    }
};

std::atomic<HWND> visibleWindow{};
std::mutex menuMutex;
Menu menu;
unsigned revision{};
std::shared_ptr<Renderer> renderer;
std::shared_ptr<const PanelPixels> panelPixels;
ComPtr<ID3D11Device> seenDevice, pendingDevice, presentThreadDevice;
std::atomic<bool> needsDevice{true};
struct Hook {
    const char* name;
    void* target{};
    void* original{};

    bool install(ISharedProxyInterface& spi, void* entry, void* detour) {
        if (!entry || spi.InstallHook(name, entry, detour, &original) != SPIReturn::Success) return false;
        target = entry;
        return true;
    }
    bool remove(ISharedProxyInterface& spi) {
        if (!target) return true;
        if (spi.UninstallHook(name) != SPIReturn::Success) return false;
        target = nullptr;
        return true;
    }
};
std::mutex hookMutex;
ISharedProxyInterface* settingsSPI{};
HMODULE graphicsFactoryModule{};
Hook chainFactory{"AssortedAsiMenu.Factory"}, chainFactory2{"AssortedAsiMenu.Factory2"};
Hook presentHooks[]{{"AssortedAsiMenu.Present"}, {"AssortedAsiMenu.PresentAlt"}};
Hook present1Hooks[]{{"AssortedAsiMenu.Present1"}, {"AssortedAsiMenu.Present1Alt"}};
std::atomic<bool> presentationFound{};
std::atomic<bool> gamePresentationSeen{};
bool triedPresentationProbe{};
DWORD inputThread{};
HHOOK inputHook{};
HWND openRequested{};

constexpr ULONGLONG inputGraceMs = 48;

struct InputPress {
    ULONGLONG deadline{}, lastMessage{}, fallbackAt{};
    bool sampled{}, down{};
    POINT cursor{};
    bool hasCursor{};

    bool sample(bool pressed, ULONGLONG now) {
        if (sampled && pressed && !down && (!lastMessage || now - lastMessage >= inputGraceMs))
            deadline = now + inputGraceMs;
        sampled = true;
        down = pressed;
        if (!deadline || now < deadline) return false;
        deadline = 0;
        return true;
    }

    bool alreadyHandled(DWORD time) const {
        return fallbackAt && static_cast<LONG>(time - static_cast<DWORD>(fallbackAt)) <= 0;
    }

    void handledByMessage(ULONGLONG now) {
        lastMessage = now;
        deadline = 0;
    }
};

std::array<InputPress, 256> inputPresses;
bool samplingInput{};

struct ShortcutPoll {
    unsigned key{};
    bool down{};

    bool update(unsigned currentKey, bool pressed) {
        const bool opens = key == currentKey && pressed && !down;
        key = currentKey;
        down = pressed;
        return opens;
    }
};

bool keyboardPress(const MSG& message) {
    return message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN ||
           (message.message == WM_KEYUP && message.wParam == VK_SNAPSHOT);
}

bool initialPress(const MSG& message) {
    return message.message == WM_KEYUP || !(message.lParam & (1LL << 30));
}

int menuHit(float x, float y) {
    const int count = (std::min)(asi_menu::shownRows, menu.rowCount());
    if (x < 8 || x >= panelWidth - 8 || y < firstRowY || y >= firstRowY + rowHeight * count)
        return -1;
    const auto rowY = static_cast<int>(y) - firstRowY;
    return rowY % rowHeight < 30 ? menu.nav.firstVisible(menu.rowCount()) + rowY / rowHeight : -1;
}

int clickedRow(const MSG& message) {
    POINT cursor{GET_X_LPARAM(message.lParam), GET_Y_LPARAM(message.lParam)};
    if (message.hwnd != menu.game) {
        if (!IsChild(menu.game, message.hwnd)) return -1;
        MapWindowPoints(message.hwnd, menu.game, &cursor, 1);
    }
    RECT client{};
    if (!GetClientRect(menu.game, &client) || client.right <= 0 || client.bottom <= 0) return -1;
    const auto width = static_cast<float>(menu.frame.cx), height = static_cast<float>(menu.frame.cy);
    const auto box = panelBounds(width, height);
    if (box.width <= 0 || box.height <= 0) return -1;
    const float x = (cursor.x * width / client.right - box.left) * panelWidth / box.width;
    const float y = (cursor.y * height / client.bottom - box.top) * panelHeight / box.height;
    return menuHit(x, y);
}

void toggleKeyCapture();

void activate(bool select) {
    const auto* page = menu.provider();
    const auto selected = menu.nav.selected;
    if (menu.settings()) {
        if (select && selected == 0) toggleKeyCapture();
    } else if (!page) {
        if (!select) return;
        if (selected == static_cast<int>(menu.providers.size())) menu.nav.enter(settingsPage);
        else menu.showProvider(selected);
    } else if (selected < static_cast<int>(page->data.count)) {
        if (page->actions & (1u << selected)) {
            if (!select) return;
            menu.values |= 1u << selected;
            menu.closeOrBack(Action::Close);
        } else {
            menu.values ^= 1u << selected;
        }
    } else if (select) {
        menu.closeOrBack(Action::Close);
    }
    menu.error = false;
    ++revision;
}

void toggleKeyCapture() {
    menu.capturing = !menu.capturing;
    menu.error = false;
    ++revision;
}

// Consume menu controls only while the game owns focus and the panel is open.
bool handleInput(const MSG& message) {
    if (!menu.visible || menu.action != Action::None || menu.saving ||
        menu.game != GetForegroundWindow()) return false;
    if (!menu.drawn && (!keyboardPress(message) ||
        (message.wParam != menu.shortcut && message.wParam != VK_ESCAPE && message.wParam != VK_BACK)))
        return false;
    if (message.message == WM_RBUTTONDOWN && menu.capturing) {
        toggleKeyCapture();
        return true;
    }
    if (message.message == WM_LBUTTONDOWN) {
        const auto row = clickedRow(message);
        if (menu.capturing) {
            if (row == 0) toggleKeyCapture();
            return true;
        }
        if (row < 0) return false;
        menu.nav.selected = row;
        activate(true);
        return true;
    }
    if (!keyboardPress(message)) return false;
    const bool initialKey = initialPress(message);
    if (menu.capturing) {
        if (initialKey && isKeyboardKey(static_cast<unsigned>(message.wParam))) {
            menu.requestedShortcut = static_cast<unsigned>(message.wParam);
            menu.closeOrBack(Action::Rebind);
        }
        return true;
    }
    if (message.wParam == menu.shortcut && message.wParam != VK_BACK) {
        if (initialKey && menu.shortcutArmed) menu.closeOrBack(Action::Close);
        return true;
    }
    switch (message.wParam) {
    case VK_UP:
    case VK_DOWN:
    case VK_NUMPAD8:
    case VK_NUMPAD2:
        menu.nav.move(menu.rowCount(), message.wParam == VK_DOWN || message.wParam == VK_NUMPAD2 ? 1 : -1);
        ++revision;
        return true;
    case VK_ESCAPE:
        if (initialKey) menu.closeOrBack(Action::Close);
        return true;
    case VK_BACK:
        if (initialKey && (menu.shortcut != VK_BACK || menu.shortcutArmed))
            menu.closeOrBack(menu.nav.page == -1 ? Action::Close : Action::Back);
        return true;
    case VK_LEFT:
    case VK_RIGHT:
        if (initialKey) activate(false);
        return true;
    case VK_RETURN:
    case VK_SPACE:
        if (initialKey) activate(true);
        return true;
    default:
        return false;
    }
}

unsigned pressKey(const MSG& message) {
    if (message.message == WM_LBUTTONDOWN) return VK_LBUTTON;
    if (message.message == WM_RBUTTONDOWN) return VK_RBUTTON;
    return keyboardPress(message) && message.wParam < inputPresses.size()
        ? static_cast<unsigned>(message.wParam) : 0;
}

bool handleMessagePress(const MSG& message, ULONGLONG now) {
    const auto key = pressKey(message);
    if (!key) return false;
    auto& press = inputPresses[key];
    if (press.alreadyHandled(message.time) && menu.game == GetForegroundWindow() &&
        (message.hwnd == menu.game || IsChild(menu.game, message.hwnd))) return true;
    if (!handleInput(message)) return false;
    press.handledByMessage(now);
    return true;
}

bool pollMenuKey(unsigned key, bool down, ULONGLONG now) {
    auto& press = inputPresses[key];
    const bool mouse = key == VK_LBUTTON || key == VK_RBUTTON;
    if (mouse && down && !press.down)
        press.hasCursor = GetCursorPos(&press.cursor) != FALSE;
    if (!press.sample(down, now)) return false;
    MSG message{menu.game, key == VK_SNAPSHOT ? UINT{WM_KEYUP} : UINT{WM_KEYDOWN}, key};
    if (mouse) {
        auto cursor = press.cursor;
        if (!press.hasCursor || !ScreenToClient(menu.game, &cursor)) return false;
        message.message = key == VK_LBUTTON ? WM_LBUTTONDOWN : WM_RBUTTONDOWN;
        message.lParam = MAKELPARAM(cursor.x, cursor.y);
    }
    if (!handleInput(message)) return false;
    press.fallbackAt = now;
    return true;
}

void pollMenuInput(HWND foreground, ULONGLONG now) {
    if (!menu.visible || !foreground || menu.game != foreground) {
        if (samplingInput) {
            for (auto& press : inputPresses) {
                press.sampled = false;
                press.deadline = press.lastMessage = 0;
            }
            samplingInput = false;
        }
        return;
    }
    samplingInput = true;
    constexpr unsigned controls[]{VK_ESCAPE, VK_BACK, VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT,
        VK_NUMPAD8, VK_NUMPAD2, VK_RETURN, VK_SPACE, VK_LBUTTON, VK_RBUTTON};
    const bool capturing = menu.capturing;
    for (unsigned key = 1; key < inputPresses.size(); ++key) {
        if (key == menu.shortcut || std::find(std::begin(controls), std::end(controls), key) != std::end(controls) ||
            (capturing && isKeyboardKey(key))) {
            pollMenuKey(key, (GetAsyncKeyState(static_cast<int>(key)) & 0x8000) != 0, now);
        } else {
            inputPresses[key].sampled = false;
            inputPresses[key].deadline = 0;
        }
    }
}

LRESULT CALLBACK inspectInput(int code, WPARAM remove, LPARAM parameter) {
    if (code == HC_ACTION && remove == PM_REMOVE) {
        const auto message = reinterpret_cast<MSG*>(parameter);
        std::lock_guard guard(menuMutex);
        const bool opensMenu = !menu.visible && keyboardPress(*message) &&
            message->wParam == menu.shortcut && message->hwnd && message->hwnd == GetForegroundWindow();
        if (opensMenu && initialPress(*message)) openRequested = message->hwnd;
        if (opensMenu || handleMessagePress(*message, GetTickCount64())) {
            message->message = WM_NULL;
            message->wParam = message->lParam = 0;
        }
    }
    return CallNextHookEx(nullptr, code, remove, parameter);
}

void watchInput(HWND window) {
    const auto thread = GetWindowThreadProcessId(window, nullptr);
    if (!thread || inputThread == thread) return;
    if (inputHook && !UnhookWindowsHookEx(inputHook)) return;
    inputHook = SetWindowsHookExW(WH_GETMESSAGE, inspectInput, nullptr, thread);
    inputThread = inputHook ? thread : 0;
}

void queueDevice(const ComPtr<ID3D11Device>& device) {
    if (!device) return;
    if (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) {
        needsDevice.store(false);
        return;
    }
    std::lock_guard guard(menuMutex);
    if (seenDevice.Get() == device.Get()) return;
    seenDevice = pendingDevice = device;
    needsDevice.store(false);
}

std::shared_ptr<Renderer> prepareOnPresentThread(const ComPtr<ID3D11Device>& device) {
    {
        std::lock_guard guard(menuMutex);
        if (renderer && renderer->uses(device.Get())) return renderer;
        if (presentThreadDevice.Get() == device.Get()) return {};
        presentThreadDevice = device;
    }
    try {
        auto prepared = std::make_shared<Renderer>();
        if (!prepared->prepare(device.Get())) return {};
        std::lock_guard guard(menuMutex);
        renderer = prepared;
        return prepared;
    } catch (...) {
        return {};
    }
}

bool drawSettings(IDXGISwapChain* swap, UINT flags) {
    if (flags & DXGI_PRESENT_TEST) return false;
    const auto window = visibleWindow.load(std::memory_order_relaxed);
    const auto caption = asi_menu::caption::frame();
    const bool warmup = needsDevice.load(std::memory_order_relaxed);
    if (!warmup && !window && !caption) return false;
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(swap->GetDesc(&desc))) return false;
    const auto owner = GetAncestor(desc.OutputWindow, GA_ROOTOWNER);
    if (!owner || !IsWindowVisible(owner)) return false;
    DWORD pid{};
    GetWindowThreadProcessId(owner, &pid);
    if (pid != GetCurrentProcessId()) return false;
    const bool menuFrame = window && owner == window;
    const bool captionFrame = caption && owner == GetForegroundWindow();
    gamePresentationSeen.store(true);
    if (warmup) {
        ComPtr<ID3D11Device> device;
        if (SUCCEEDED(swap->GetDevice(IID_PPV_ARGS(&device)))) queueDevice(device);
    }
    if (!menuFrame && !captionFrame) return false;

    std::shared_ptr<Renderer> frameRenderer;
    std::shared_ptr<const PanelPixels> pixels;
    {
        std::lock_guard guard(menuMutex);
        frameRenderer = renderer;
        if (menuFrame && menu.game == window) pixels = panelPixels;
    }
    if (!pixels && !captionFrame) return false;
    ComPtr<ID3D11Texture2D> frame;
    if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&frame)))) return false;
    ComPtr<ID3D11Device> device;
    frame->GetDevice(&device);
    if (!device) return false;
    if (!frameRenderer || !frameRenderer->uses(device.Get())) {
        if (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED)
            frameRenderer = prepareOnPresentThread(device);
        else queueDevice(device);
        if (!frameRenderer || !frameRenderer->uses(device.Get())) return false;
    }
    D3D11_TEXTURE2D_DESC frameDesc{};
    frame->GetDesc(&frameDesc);
    const auto width = static_cast<float>(frameDesc.Width), height = static_cast<float>(frameDesc.Height);
    bool drawnCaption{};
    if (captionFrame) {
        const auto scale = (std::min)(height / 1080.0f, width / (asi_menu::caption::width + 48.0f));
        const auto captionWidth = asi_menu::caption::width * scale;
        const auto captionHeight = asi_menu::caption::height * scale;
        const PanelBounds captionBox{(width - captionWidth) / 2, height * 0.73f - captionHeight / 2,
            captionWidth, captionHeight};
        drawnCaption = frameRenderer->draw(frame.Get(), caption->bytes.data(), caption->revision, true, captionBox);
    }
    if (!pixels) return drawnCaption;
    const bool drawn = frameRenderer->draw(frame.Get(), pixels->bytes.data(), pixels->revision, false,
        panelBounds(width, height));
    std::lock_guard guard(menuMutex);
    if (drawn && menu.visible && menu.game == window) {
        menu.drawn = true;
        menu.frame = {static_cast<long>(frameDesc.Width), static_cast<long>(frameDesc.Height)};
    }
    return drawn || drawnCaption;
}

struct Presentation {
    static thread_local unsigned depth;
    static thread_local bool drew;
    Presentation(IDXGISwapChain* swap, UINT flags) {
        if (depth++ == 0) drew = false;
        if (!drew) drew = drawSettings(swap, flags);
    }
    ~Presentation() { --depth; }
};
thread_local unsigned Presentation::depth{};
thread_local bool Presentation::drew{};

template<unsigned Index>
HRESULT STDMETHODCALLTYPE present(IDXGISwapChain* chain, UINT interval, UINT flags) {
    Presentation frame(chain, flags);
    return reinterpret_cast<Present>(presentHooks[Index].original)(chain, interval, flags);
}

template<unsigned Index>
HRESULT STDMETHODCALLTYPE present1(IDXGISwapChain1* chain, UINT interval, UINT flags, const DXGI_PRESENT_PARAMETERS* params) {
    Presentation frame(chain, flags);
    // An open panel can change outside the game's dirty rectangles.
    const DXGI_PRESENT_PARAMETERS fullFrame{};
    const bool overlayVisible = Presentation::drew;
    return reinterpret_cast<Present1>(present1Hooks[Index].original)(
        chain, interval, flags, overlayVisible ? &fullFrame : params);
}

void installPresentation(ISharedProxyInterface& spi, Hook (&hooks)[2], void* entry, void* first, void* second) {
    if (hooks[0].target == entry || hooks[1].target == entry) return;
    auto* hook = !hooks[0].target ? &hooks[0] : !hooks[1].target ? &hooks[1] : nullptr;
    if (hook && hook->install(spi, entry, hook == &hooks[0] ? first : second)) presentationFound.store(true);
}

void observeChain(IDXGISwapChain& chain) {
    std::lock_guard guard(hookMutex);
    if (!settingsSPI) return;
    auto** methods = *reinterpret_cast<void***>(&chain);
    installPresentation(*settingsSPI, presentHooks, methods[8],
        reinterpret_cast<void*>(&present<0>), reinterpret_cast<void*>(&present<1>));
    ComPtr<IDXGISwapChain1> modern;
    if (SUCCEEDED(chain.QueryInterface(IID_PPV_ARGS(&modern)))) {
        auto** modernMethods = *reinterpret_cast<void***>(modern.Get());
        installPresentation(*settingsSPI, present1Hooks, modernMethods[22],
            reinterpret_cast<void*>(&present1<0>), reinterpret_cast<void*>(&present1<1>));
    }
}

HRESULT STDMETHODCALLTYPE createSwapChain(IDXGIFactory* factory, IUnknown* device, DXGI_SWAP_CHAIN_DESC* desc,
    IDXGISwapChain** chain) {
    const auto result = reinterpret_cast<CreateSwapChain>(chainFactory.original)(factory, device, desc, chain);
    if (SUCCEEDED(result) && chain && *chain) observeChain(**chain);
    return result;
}

HRESULT STDMETHODCALLTYPE createSwapChainForHwnd(IDXGIFactory2* factory, IUnknown* device, HWND window,
    const DXGI_SWAP_CHAIN_DESC1* desc, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fullscreen,
    IDXGIOutput* output, IDXGISwapChain1** chain) {
    const auto result = reinterpret_cast<CreateSwapChainForHwnd>(chainFactory2.original)(
        factory, device, window, desc, fullscreen, output, chain);
    if (SUCCEEDED(result) && chain && *chain) observeChain(**chain);
    return result;
}

std::wstring modulePath(HMODULE module) {
    wchar_t path[32768]{};
    const auto size = GetModuleFileNameW(module, path, ARRAYSIZE(path));
    return size && size < ARRAYSIZE(path) ? std::wstring(path, size) : std::wstring{};
}

std::wstring adjacentLibrary(HMODULE module, const wchar_t* filename) {
    auto path = modulePath(module);
    const auto slash = path.find_last_of(L"\\/");
    if (slash == path.npos) return {};
    path.resize(slash + 1);
    path += filename;
    return path;
}

HMODULE loadedGraphicsFactory() {
    // The game can load both DXVK and system graphics libraries in one process.
    // Resolve the game's local DXGI module by exact path before the basename.
    const auto local = adjacentLibrary(nullptr, L"dxgi.dll");
    HMODULE module{};
    if (!local.empty() && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        local.c_str(), &module)) return module;
    return GetModuleHandleW(L"dxgi.dll");
}

void probePresentation() {
    if (!graphicsFactoryModule || triedPresentationProbe || gamePresentationSeen.load()) return;
    const auto path = adjacentLibrary(graphicsFactoryModule, L"d3d11.dll");
    HMODULE d3d{};
    if (path.empty() || !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, path.c_str(), &d3d)) {
        return;
    }
    const auto create = reinterpret_cast<decltype(&D3D11CreateDeviceAndSwapChain)>(
        GetProcAddress(d3d, "D3D11CreateDeviceAndSwapChain"));
    if (!create) return;
    triedPresentationProbe = true;
    // Some ASIs attach after the real swap chain exists. Only use a test device
    // on demand, and keep both halves of the graphics runtime together.
    const auto probe = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 32, 32,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!probe) return;
    DXGI_SWAP_CHAIN_DESC desc{};
    desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 1;
    desc.OutputWindow = probe;
    desc.Windowed = TRUE;
    desc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    ComPtr<IDXGISwapChain> swap;
    for (const auto driver : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        if (SUCCEEDED(create(nullptr, driver, nullptr, 0, nullptr, 0,
            D3D11_SDK_VERSION, &desc, &swap, nullptr, nullptr, nullptr))) {
            observeChain(*swap.Get());
            break;
        }
    }
    swap.Reset();
    DestroyWindow(probe);
}

void preparePendingPanel() {
    ComPtr<ID3D11Device> device;
    Menu snapshot;
    unsigned paintRevision{};
    {
        std::lock_guard guard(menuMutex);
        device = std::move(pendingDevice);
        if (menu.visible && (!panelPixels || panelPixels->revision != revision)) {
            snapshot = menu;
            paintRevision = revision;
        }
    }
    if (device) {
        auto prepared = std::make_shared<Renderer>();
        if (prepared->prepare(device.Get())) {
            std::lock_guard guard(menuMutex);
            if (seenDevice.Get() == device.Get()) renderer = std::move(prepared);
        }
    }
    if (!snapshot.visible) return;
    Bitmap bitmap;
    if (!bitmap.pixels || !bitmap.previous) return;
    std::memset(bitmap.pixels, 0, panelWidth * panelHeight * 4);
    paint(bitmap.dc, snapshot);
    auto* bitmapBytes = static_cast<BYTE*>(bitmap.pixels);
    for (int pixel = 0; pixel < panelWidth * snapshot.pageHeight(); ++pixel)
        bitmapBytes[pixel * 4 + 3] = 255;
    auto pixels = std::make_shared<PanelPixels>();
    std::memcpy(pixels->bytes.data(), bitmap.pixels, pixels->bytes.size());
    pixels->revision = paintRevision;
    std::lock_guard guard(menuMutex);
    if (menu.visible && revision == paintRevision) panelPixels = std::move(pixels);
}
}

void startInGameSettings(ISharedProxyInterface& spi) {
    std::lock_guard guard(hookMutex);
    if (graphicsFactoryModule) return;
    settingsSPI = &spi;
    graphicsFactoryModule = loadedGraphicsFactory();
    if (!graphicsFactoryModule) return;
    const auto createFactory = reinterpret_cast<decltype(&CreateDXGIFactory1)>(
        GetProcAddress(graphicsFactoryModule, "CreateDXGIFactory1"));
    ComPtr<IDXGIFactory1> factory;
    if (!createFactory || FAILED(createFactory(IID_PPV_ARGS(&factory)))) return;
    auto** methods = *reinterpret_cast<void***>(factory.Get());
    chainFactory.install(spi, methods[10], reinterpret_cast<void*>(&createSwapChain));
    ComPtr<IDXGIFactory2> modern;
    if (SUCCEEDED(factory.As(&modern))) {
        auto** modernMethods = *reinterpret_cast<void***>(modern.Get());
        chainFactory2.install(spi, modernMethods[15], reinterpret_cast<void*>(&createSwapChainForHwnd));
    }
}


std::wstring shortcutIniPath(HMODULE module) {
    wchar_t path[32768]{};
    const auto length = GetModuleFileNameW(module, path, ARRAYSIZE(path));
    if (!length || length >= ARRAYSIZE(path)) return {};
    const auto* separator = std::wcsrchr(path, L'\\');
    if (!separator) return {};
    return std::wstring(path, separator - path + 1) + L"AssortedAsiMenu.ini";
}

unsigned readShortcut(const wchar_t* path, const std::vector<MenuProvider>& providers) {
    const auto saved = *path ? GetPrivateProfileIntW(L"Menu", L"VirtualKey", 0, path) : 0;
    if (isKeyboardKey(saved)) return saved;
    const auto legacy = *path ? GetPrivateProfileIntW(L"Menu", L"Hotkey", 0, path) : 0;
    if (legacy >= 1 && legacy <= 12) return VK_F1 + legacy - 1;
    // Reuse the old UDS shortcut until the first shared binding is saved.
    for (const auto& provider : providers) {
        if (std::wcscmp(provider.data.id, L"universal-dynamic-stats") == 0 &&
            provider.data.hotkey >= 1 && provider.data.hotkey <= 12) return VK_F1 + provider.data.hotkey - 1;
    }
    return VK_F11;
}

bool saveShortcut(const wchar_t* path, unsigned key) {
    if (!*path || !isKeyboardKey(key)) return false;
    wchar_t value[4]{};
    swprintf_s(value, L"%u", key);
    return WritePrivateProfileStringW(L"Menu", L"VirtualKey", value, path) != FALSE;
}

void showSettings(HWND window, std::vector<MenuProvider> providers) {
    std::lock_guard guard(menuMutex);
    std::wstring last;
    if (const auto* page = menu.provider()) last = page->data.id;
    menu.providers = std::move(providers);
    const auto previous = std::find_if(menu.providers.begin(), menu.providers.end(), [&](const auto& option) {
        return last == option.data.id;
    });
    if (previous != menu.providers.end()) {
        menu.nav.page = static_cast<int>(previous - menu.providers.begin());
        menu.values = previous->data.values;
    } else if (!menu.settings()) menu.nav.page = -1;
    menu.nav.selected = (std::clamp)(menu.nav.selected, 0, menu.rowCount() - 1);
    menu.game = window;
    menu.visible = true;
    menu.drawn = menu.error = menu.capturing = menu.shortcutArmed = false;
    inputPresses = {};
    panelPixels.reset();
    ++revision;
    visibleWindow.store(window);
}

void toggleSettings(ISharedProxyInterface& spi, HWND window) {
    if (!window || GetForegroundWindow() != window) return;
    {
        std::lock_guard guard(menuMutex);
        if (menu.visible) return;
    }
    auto providers = discoverMenuProviders();
    if (providers.empty()) return;
    startInGameSettings(spi);
    probePresentation();
    watchInput(window);
    showSettings(window, std::move(providers));
}

void pumpSettings(const wchar_t* settingPath = L"") {
    asi_menu::caption::prepare();
    preparePendingPanel();
    MenuProvider provider;
    bool hasProvider{};
    unsigned values{}, newShortcut{};
    Action action{};
    {
        std::lock_guard guard(menuMutex);
        action = menu.action;
        if (action == Action::None) return;
        menu.action = Action::None;
        menu.saving = true;
        if (action == Action::Rebind) {
            newShortcut = menu.requestedShortcut;
        } else if (const auto* current = menu.provider()) {
            provider = *current;
            values = menu.values;
            hasProvider = true;
        }
    }
    bool saved = true;
    if (action == Action::Rebind) {
        saved = saveShortcut(settingPath, newShortcut);
    } else if (hasProvider) {
        const auto changed = values ^ provider.data.values;
        if (changed) saved = saveMenuProvider(provider, changed, values, 0);
    }
    std::lock_guard guard(menuMutex);
    menu.saving = false;
    menu.error = !saved;
    if (action == Action::Rebind) {
        if (saved) {
            menu.shortcut = newShortcut;
            menu.shortcutArmed = false;
        }
        menu.capturing = false;
    } else if (saved) {
        if (hasProvider) menu.providers[menu.nav.page].data.values = values;
        if (action == Action::Back) {
            menu.back();
        } else {
            visibleWindow.store(nullptr);
            menu.visible = menu.drawn = false;
            panelPixels.reset();
        }
    }
    ++revision;
}

bool stopInGameSettings(ISharedProxyInterface& spi) {
    if (inputHook && !UnhookWindowsHookEx(inputHook)) return false;
    inputHook = nullptr;
    inputThread = 0;
    {
        std::lock_guard guard(menuMutex);
        visibleWindow.store(nullptr);
        menu = {};
        inputPresses = {};
        samplingInput = false;
        openRequested = nullptr;
        renderer.reset();
        panelPixels.reset();
        seenDevice.Reset();
        pendingDevice.Reset();
        presentThreadDevice.Reset();
        needsDevice.store(true);
    }
    {
        std::lock_guard guard(hookMutex);
        settingsSPI = nullptr;
    }
    bool removed = chainFactory.remove(spi);
    removed = chainFactory2.remove(spi) && removed;
    for (auto& hook : presentHooks) removed = hook.remove(spi) && removed;
    for (auto& hook : present1Hooks) removed = hook.remove(spi) && removed;
    if (!removed) return false;
    presentationFound.store(false);
    gamePresentationSeen.store(false);
    triedPresentationProbe = false;
    graphicsFactoryModule = nullptr;
    return true;
}
}

namespace {
HANDLE menuStop{}, menuThread{};
HMODULE providerModule{};
std::mutex captionGate;
bool hosting{};

void enableCaptions(bool enabled) {
    std::lock_guard guard(captionGate);
    hosting = enabled;
    if (!enabled) asi_menu::caption::submit(nullptr, 0, 0);
}

DWORD WINAPI runMenu(void* context) noexcept {
    auto& spi = *static_cast<ISharedProxyInterface*>(context);
    wchar_t name[80]{};
    swprintf_s(name, L"Local\\AssortedAsiMenu-owner-%lu", GetCurrentProcessId());
    const auto lease = CreateMutexW(nullptr, FALSE, name);
    if (!lease) return 1;
    bool owner{}, preferred{}, retiring{};
    uds::ShortcutPoll shortcutPoll;
    HWND lastWindow{};
    // Let the proxy finish dispatching ordinary startup attachments first.
    ULONGLONG nextDiscovery = GetTickCount64() + 750;
    std::wstring shortcutPath;
    auto release = [&]() {
        enableCaptions(false);
        if (!uds::stopInGameSettings(spi)) return false;
        ReleaseMutex(lease);
        owner = retiring = false;
        return true;
    };
    // Only the elected host owns the menu and caption presentation hooks.
    while (WaitForSingleObject(menuStop, owner ? 16 : 100) == WAIT_TIMEOUT) {
        try {
            const auto now = GetTickCount64();
            if (now >= nextDiscovery) {
                nextDiscovery = now + 500;
                const auto providers = uds::discoverMenuProviders();
                if (!providers.empty()) {
                    preferred = uds::preferredHost(providers) == providerModule;
                    retiring = retiring || (owner && !preferred);
                }
            }
            if (retiring) {
                release();
                continue;
            }
            if (!owner) {
                if (!preferred) continue;
                const auto result = WaitForSingleObject(lease, 0);
                if (result != WAIT_OBJECT_0 && result != WAIT_ABANDONED) continue;
                owner = true;
                shortcutPath = uds::shortcutIniPath(providerModule);
                const auto providers = uds::discoverMenuProviders();
                {
                    std::lock_guard guard(uds::menuMutex);
                    uds::menu.shortcut = uds::readShortcut(shortcutPath.c_str(), providers);
                }
                shortcutPoll = {};
                lastWindow = nullptr;
                uds::startInGameSettings(spi);
                enableCaptions(true);
            }
            const auto window = GetForegroundWindow();
            if (window != lastWindow) {
                DWORD pid{};
                GetWindowThreadProcessId(window, &pid);
                if (pid == GetCurrentProcessId() && GetAncestor(window, GA_ROOTOWNER) == window)
                    uds::watchInput(window);
                lastWindow = window;
            }
            bool openMenu{};
            {
                std::lock_guard guard(uds::menuMutex);
                const auto shortcut = uds::menu.shortcut;
                const bool keyDown = (GetAsyncKeyState(shortcut) & 0x8000) != 0;
                const bool shortcutPressed = shortcutPoll.update(shortcut, keyDown);
                if (!keyDown) uds::menu.shortcutArmed = true;
                uds::pollMenuInput(window, now);
                const bool requested = uds::openRequested && uds::openRequested == window;
                uds::openRequested = nullptr;
                openMenu = !uds::menu.visible && (requested || shortcutPressed);
            }
            if (openMenu) {
                DWORD pid{};
                GetWindowThreadProcessId(window, &pid);
                if (pid == GetCurrentProcessId() && GetAncestor(window, GA_ROOTOWNER) == window)
                    uds::toggleSettings(spi, window);
            }
            if (asi_menu::caption::pending()) uds::probePresentation();
            uds::pumpSettings(shortcutPath.c_str());
        } catch (...) {}
    }
    // Keep the lease until the proxy accepts every unhook. Detachment can
    // report failure while a hook is still active, keeping its module loaded.
    while (owner && !release()) Sleep(250);
    CloseHandle(lease);
    return 0;
}
}

extern "C" __declspec(dllexport) int AssortedAsiMenuCaptionV2(
    const wchar_t* text, uint32_t length, uint32_t milliseconds) noexcept {
    std::lock_guard guard(captionGate);
    if (!hosting) return 0;
    asi_menu::caption::submit(text, length, milliseconds);
    return 1;
}

void asi_menu::start(ISharedProxyInterface& spi, HMODULE module, SPIGameVersion game) noexcept {
    if (menuStop) return;
    switch (game) {
    case SPIGameVersion::LE1: uds::colors = uds::le1Colors; break;
    case SPIGameVersion::LE2: uds::colors = uds::le2Colors; break;
    case SPIGameVersion::LE3: uds::colors = uds::le3Colors; break;
    default: return;
    }
    if (!module && !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
        GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<LPCWSTR>(&runMenu), &module)) return;
    providerModule = module;
    menuStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!menuStop) return;
    menuThread = CreateThread(nullptr, 0, runMenu, &spi, 0, nullptr);
    if (!menuThread) {
        CloseHandle(menuStop);
        menuStop = nullptr;
    }
}

bool asi_menu::stop() noexcept {
    if (menuThread) {
        SetEvent(menuStop);
        if (WaitForSingleObject(menuThread, 5000) != WAIT_OBJECT_0) return false;
        CloseHandle(menuThread);
        CloseHandle(menuStop);
        menuThread = menuStop = nullptr;
    }
    return true;
}
