#include "InGameSettings.hpp"
#include "Diagnostics.hpp"
#include "InGameSettingsVertex.generated.h"
#include "InGameSettingsPixel.generated.h"
#include <SPI.h>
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
struct Toggle { const wchar_t* label; unsigned flag; };
struct Palette {
    COLORREF border, background, header, divider, selection, row, text, accent, hint;
};
#ifdef SDK_TARGET_LE1
constexpr Toggle toggles[] = {{L"Show extra stats", ShowExtraStats}};
constexpr Palette colors{RGB(69, 147, 193), RGB(8, 19, 36), RGB(19, 53, 77), RGB(49, 110, 152),
    RGB(33, 84, 113), RGB(18, 45, 67), RGB(224, 241, 255), RGB(105, 224, 247), RGB(158, 198, 220)};
#elif defined(SDK_TARGET_LE2)
constexpr Toggle toggles[] = {{L"Round RPM", RoundRpm}, {L"Round damage", RoundDamage},
    {L"Show RPM with reload", ShowReloadRpm}, {L"Show RPM in magazine", ShowMagazineRpm}};
constexpr Palette colors{RGB(169, 103, 51), RGB(29, 18, 13), RGB(58, 32, 18), RGB(121, 68, 35),
    RGB(88, 47, 24), RGB(48, 30, 21), RGB(246, 235, 225), RGB(255, 177, 100), RGB(216, 180, 151)};
#else
constexpr Toggle toggles[] = {{L"Round RPM", RoundRpm}, {L"Round damage", RoundDamage}};
constexpr Palette colors{RGB(63, 131, 179), RGB(9, 20, 43), RGB(14, 35, 67), RGB(52, 113, 153),
    RGB(27, 67, 102), RGB(18, 42, 73), RGB(223, 245, 255), RGB(92, 207, 241), RGB(145, 190, 215)};
#endif
constexpr int hotkeyRow = std::size(toggles), saveRow = hotkeyRow + 1, rowCount = saveRow + 1;
constexpr int firstRowY = 45, rowHeight = 34, panelWidth = 372, panelHeight = firstRowY + rowHeight * rowCount + 29;
constexpr int headerIconSize = 24;
constexpr int headerIconX = panelWidth - headerIconSize - 11;
using Present = HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1 = HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using CreateSwapChain = HRESULT (STDMETHODCALLTYPE*)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
using CreateSwapChainForHwnd = HRESULT (STDMETHODCALLTYPE*)(IDXGIFactory2*, IUnknown*, HWND,
    const DXGI_SWAP_CHAIN_DESC1*, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);

struct Menu {
    HWND game{};
    InGameSettingsValues initial{}, draft{};
    int selected{};
    bool visible{}, drawn{}, saveRequested{}, saving{}, error{};
    SIZE frame{};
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

HICON gameHeaderIcon() {
    // All three game executables use icon group 103 for their distinct application icon.
    constexpr int gameIconResource = 103;
    static const std::unique_ptr<std::remove_pointer_t<HICON>, decltype(&DestroyIcon)> icon(
        static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(gameIconResource),
            IMAGE_ICON, headerIconSize, headerIconSize, LR_DEFAULTCOLOR)), DestroyIcon);
    return icon.get();
}

void paint(HDC dc, const Menu& menu) {
    fill(dc, {0, 0, panelWidth, panelHeight}, colors.border);
    fill(dc, {2, 2, panelWidth - 2, panelHeight - 2}, colors.background);
    fill(dc, {2, 2, panelWidth - 2, 38}, colors.header);
    fill(dc, {2, 37, panelWidth - 2, 38}, colors.divider);
    SetBkMode(dc, TRANSPARENT);
    const auto title = CreateFontW(-22, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    const auto body = CreateFontW(-17, 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    const auto initial = SelectObject(dc, title ? title : GetStockObject(DEFAULT_GUI_FONT));
    label(dc, L"Dynamic Stats", {13, 2, headerIconX - 8, 37}, colors.text);
    if (const auto icon = gameHeaderIcon())
        DrawIconEx(dc, headerIconX, 7, icon, headerIconSize, headerIconSize, 0, nullptr, DI_NORMAL);
    SelectObject(dc, body ? body : GetStockObject(DEFAULT_GUI_FONT));
    wchar_t hotkey[32]{}, shortcut[80]{};
    swprintf_s(hotkey, L"‹   F%u   ›", menu.draft.hotkey);
    for (int row = 0; row < rowCount; ++row) {
        const long y = firstRowY + rowHeight * row;
        const bool selected = menu.selected == row;
        fill(dc, {8, y, panelWidth - 8, y + 30}, selected ? colors.selection : colors.row);
        if (selected) fill(dc, {8, y, 11, y + 30}, colors.accent);
        const RECT text{17, y, panelWidth - 17, y + 30};
        if (row < hotkeyRow) {
            label(dc, toggles[row].label, text, colors.text);
            label(dc, menu.draft.display & toggles[row].flag ? L"ON" : L"OFF", text, colors.accent, DT_RIGHT);
        } else if (row == hotkeyRow) {
            label(dc, L"Settings hotkey", text, colors.text);
            label(dc, hotkey, text, colors.accent, DT_RIGHT);
        } else label(dc, L"Save and close", text, colors.text);
    }
    swprintf_s(shortcut, L"↑↓ Select    ←→ Change    F%u / Esc Close", menu.initial.hotkey);
    label(dc, menu.error ? L"Could not save DynamicStats.ini" : shortcut,
        {13, panelHeight - 29, panelWidth - 13, panelHeight - 4}, menu.error ? RGB(255, 170, 130) : colors.hint);
    SelectObject(dc, initial);
    if (title) DeleteObject(title);
    if (body) DeleteObject(body);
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
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> resource;
    unsigned painted{};
    std::mutex drawing;

    bool recordPanel(ID3D11DeviceContext& context, ID3D11RenderTargetView* target,
        const PanelPixels& pixels, const PanelBounds& box) {
        if (painted != pixels.revision) {
            D3D11_MAPPED_SUBRESOURCE data{};
            if (FAILED(context.Map(texture.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &data))) return false;
            for (int y = 0; y < panelHeight; ++y) {
                std::memcpy(static_cast<BYTE*>(data.pData) + y * data.RowPitch,
                    pixels.bytes.data() + y * panelWidth * 4, panelWidth * 4);
            }
            context.Unmap(texture.Get(), 0);
        }
        const D3D11_VIEWPORT viewport{box.left, box.top, box.width, box.height, 0, 1};
        context.RSSetViewports(1, &viewport);
        context.OMSetRenderTargets(1, &target, nullptr);
        context.IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        context.VSSetShader(vertex.Get(), nullptr, 0);
        context.PSSetShader(pixel.Get(), nullptr, 0);
        context.PSSetShaderResources(0, 1, resource.GetAddressOf());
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
        D3D11_TEXTURE2D_DESC tex{};
        tex.Width = panelWidth;
        tex.Height = panelHeight;
        tex.MipLevels = tex.ArraySize = tex.SampleDesc.Count = 1;
        tex.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        tex.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        tex.Usage = D3D11_USAGE_DYNAMIC;
        tex.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        D3D11_SAMPLER_DESC sampling{};
        sampling.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
        sampling.AddressU = sampling.AddressV = sampling.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sampling.ComparisonFunc = D3D11_COMPARISON_NEVER;
        if (FAILED(current->CreateVertexShader(settingsVertex, sizeof(settingsVertex), nullptr, &vertex)) ||
            FAILED(current->CreatePixelShader(settingsPixel, sizeof(settingsPixel), nullptr, &pixel)) ||
            FAILED(current->CreateSamplerState(&sampling, &sampler)) ||
            FAILED(current->CreateTexture2D(&tex, nullptr, &texture)) ||
            FAILED(current->CreateShaderResourceView(texture.Get(), nullptr, &resource))) return false;
        device = current;
        return true;
    }

    bool uses(ID3D11Device* current) const { return device.Get() == current; }

    bool draw(ID3D11Texture2D* frame, const PanelPixels& pixels, const PanelBounds& box) {
        std::unique_lock access(drawing, std::try_to_lock);
        if (!access) return false;
        ComPtr<ID3D11RenderTargetView> target;
        if (FAILED(device->CreateRenderTargetView(frame, nullptr, &target))) return false;
        if (immediate) {
            ComPtr<ID3DDeviceContextState> previous;
            immediate->SwapDeviceContextState(panelState.Get(), &previous);
            const bool drawn = recordPanel(*immediate.Get(), target.Get(), pixels, box);
            // Release the back-buffer binding before the panel state is saved.
            immediate->OMSetRenderTargets(0, nullptr, nullptr);
            immediate->SwapDeviceContextState(previous.Get(), nullptr);
            if (!drawn) return false;
        } else {
            if (!recordPanel(*deferred.Get(), target.Get(), pixels, box)) return false;
            ComPtr<ID3D11CommandList> commands;
            if (FAILED(deferred->FinishCommandList(FALSE, &commands))) return false;
            ComPtr<ID3D11DeviceContext> context;
            device->GetImmediateContext(&context);
            context->ExecuteCommandList(commands.Get(), TRUE);
        }
        painted = pixels.revision;
        return true;
    }
};

std::atomic<HWND> requested{};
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
Hook chainFactory{"UniversalDynamicStats.SettingsFactory"}, chainFactory2{"UniversalDynamicStats.SettingsFactory2"};
Hook presentHooks[]{{"UniversalDynamicStats.SettingsPresent"}, {"UniversalDynamicStats.SettingsPresentAlt"}};
Hook present1Hooks[]{{"UniversalDynamicStats.SettingsPresent1"}, {"UniversalDynamicStats.SettingsPresent1Alt"}};
std::atomic<bool> presentationFound{};
std::atomic<bool> gamePresentationSeen{};
bool triedPresentationProbe{};
DWORD inputThread{};
HHOOK inputHook{};
#if defined(UDS_LE3_DIAGNOSTICS) || defined(UDS_SETTINGS_DIAGNOSTICS)
void (*trace)(const char*){};
bool tracedFrame{};
#endif
#ifdef UDS_SETTINGS_DIAGNOSTICS
std::atomic<unsigned> frameChecks{};
void traceFrameOnce(unsigned flag, const char* message) {
    if (trace && !(frameChecks.fetch_or(flag,std::memory_order_relaxed)&flag)) trace(message);
}
#endif

int clickedRow(const MSG& message) {
    if (message.hwnd != menu.game) return -1;
    RECT client{};
    if (!GetClientRect(menu.game, &client) || client.right <= 0 || client.bottom <= 0) return -1;
    const auto width = static_cast<float>(menu.frame.cx), height = static_cast<float>(menu.frame.cy);
    const auto box = panelBounds(width, height);
    if (box.width <= 0 || box.height <= 0) return -1;
    const float x = (GET_X_LPARAM(message.lParam) * width / client.right - box.left) * panelWidth / box.width;
    const float y = (GET_Y_LPARAM(message.lParam) * height / client.bottom - box.top) * panelHeight / box.height;
    if (x < 8 || x >= panelWidth - 8 || y < firstRowY || y >= firstRowY + rowHeight * rowCount)
        return -1;
    const auto rowY = static_cast<int>(y) - firstRowY;
    return rowY % rowHeight < 30 ? rowY / rowHeight : -1;
}

void activate(int direction) {
    if (menu.selected < hotkeyRow) {
        menu.draft.display ^= toggles[menu.selected].flag;
    } else if (menu.selected == hotkeyRow) {
        auto key = static_cast<int>(menu.draft.hotkey);
        do { key = (key + 11 + direction) % 12 + 1; } while (!validSettingsHotkey(key));
        menu.draft.hotkey = static_cast<unsigned>(key);
    } else {
        menu.saveRequested = true;
    }
    menu.error = false;
    ++revision;
}

bool handleInput(const MSG& message) {
    if (!menu.visible || !menu.drawn || menu.saveRequested || menu.saving || menu.game != GetForegroundWindow())
        return false;
    if (message.message == WM_LBUTTONDOWN) {
        const auto row = clickedRow(message);
        if (row >= 0) {
            menu.selected = row;
            activate(1);
            return true;
        }
        return false;
    }
    if (message.message != WM_KEYDOWN) return false;
    switch (message.wParam) {
    case VK_UP:
    case VK_DOWN:
        menu.selected = (menu.selected + rowCount + (message.wParam == VK_DOWN ? 1 : -1)) % rowCount;
        ++revision;
        return true;
    case VK_ESCAPE:
    case VK_LEFT:
    case VK_RIGHT:
    case VK_RETURN:
    case VK_SPACE:
        if (!(message.lParam & (1LL << 30))) {
            if (message.wParam == VK_ESCAPE) menu.saveRequested = true;
            else if (menu.selected != saveRow || message.wParam == VK_RETURN || message.wParam == VK_SPACE)
                activate(message.wParam == VK_LEFT ? -1 : 1);
        }
        return true;
    default:
        return false;
    }
}

LRESULT CALLBACK inspectInput(int code, WPARAM remove, LPARAM parameter) {
    if (code == HC_ACTION && remove == PM_REMOVE) {
        const auto message = reinterpret_cast<MSG*>(parameter);
        std::lock_guard guard(menuMutex);
        if (handleInput(*message)) {
            message->message = WM_NULL;
            message->wParam = message->lParam = 0;
        }
    }
    return CallNextHookEx(nullptr, code, remove, parameter);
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

// Draw on the game's swap chain and restore the render state before presenting.
bool drawSettings(IDXGISwapChain* swap, UINT flags) {
    if (flags & DXGI_PRESENT_TEST) return false;
    const auto window = visibleWindow.load(std::memory_order_relaxed);
    const bool warmup = needsDevice.load(std::memory_order_relaxed);
    if (!warmup && !window) return false;
#ifdef UDS_SETTINGS_DIAGNOSTICS
    if (window) traceFrameOnce(1,"Present callback reached with menu open.");
#endif
    DXGI_SWAP_CHAIN_DESC desc{};
    if (FAILED(swap->GetDesc(&desc))) return false;
    const auto owner = GetAncestor(desc.OutputWindow, GA_ROOT);
    if (warmup && owner && IsWindowVisible(owner)) {
        DWORD pid{};
        GetWindowThreadProcessId(owner, &pid);
        if (pid == GetCurrentProcessId()) {
            gamePresentationSeen.store(true);
            ComPtr<ID3D11Device> device;
            if (SUCCEEDED(swap->GetDevice(IID_PPV_ARGS(&device)))) queueDevice(device);
        }
    }
    if (!window) return false;
    if (GetAncestor(desc.OutputWindow, GA_ROOTOWNER) != window) {
#ifdef UDS_SETTINGS_DIAGNOSTICS
        traceFrameOnce(2,"Present swap-chain window does not match the menu window.");
#endif
        return false;
    }
#ifdef UDS_SETTINGS_DIAGNOSTICS
    traceFrameOnce(4,"Present swap-chain window matched.");
#endif
    gamePresentationSeen.store(true);

    std::shared_ptr<Renderer> frameRenderer;
    std::shared_ptr<const PanelPixels> pixels;
    {
        std::lock_guard guard(menuMutex);
        if (menu.game != window) return false;
        frameRenderer = renderer;
        pixels = panelPixels;
    }
    ComPtr<ID3D11Texture2D> frame;
    if (FAILED(swap->GetBuffer(0, IID_PPV_ARGS(&frame)))) {
#ifdef UDS_SETTINGS_DIAGNOSTICS
        traceFrameOnce(8,"Swap chain could not supply a Direct3D 11 back buffer.");
#endif
        return false;
    }
    ComPtr<ID3D11Device> device;
    frame->GetDevice(&device);
    if (!device) return false;
    if (!frameRenderer || !frameRenderer->uses(device.Get())) {
        if (device->GetCreationFlags() & D3D11_CREATE_DEVICE_SINGLETHREADED) {
            if (!pixels) return false;
            frameRenderer = prepareOnPresentThread(device);
        } else queueDevice(device);
        if (!frameRenderer || !frameRenderer->uses(device.Get())) {
#ifdef UDS_SETTINGS_DIAGNOSTICS
            traceFrameOnce(16,"Renderer unavailable for back-buffer device.");
#endif
            return false;
        }
    }
    if (!pixels) return false;
    D3D11_TEXTURE2D_DESC frameDesc{};
    frame->GetDesc(&frameDesc);
    const auto bounds = panelBounds(static_cast<float>(frameDesc.Width), static_cast<float>(frameDesc.Height));
    const bool drawn = frameRenderer->draw(frame.Get(), *pixels, bounds);
    std::lock_guard guard(menuMutex);
    if (menu.game != window) return drawn;
    menu.drawn = drawn;
    menu.frame = {static_cast<long>(frameDesc.Width), static_cast<long>(frameDesc.Height)};
#if defined(UDS_LE3_DIAGNOSTICS) || defined(UDS_SETTINGS_DIAGNOSTICS)
    if (!tracedFrame && trace) {
        trace(drawn ? "F11: rendered the menu into the game frame."
                    : "F11: could not draw to the D3D11 back buffer.");
        tracedFrame = true;
    }
#endif
    return drawn;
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
#ifdef UDS_SETTINGS_DIAGNOSTICS
        if (trace) trace("Late fallback skipped: matching D3D11 library is not loaded beside DXGI.");
#endif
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
#ifdef UDS_SETTINGS_DIAGNOSTICS
    if (trace) trace(presentationFound.load() ? "Late fallback found a presentation entry." :
        "Late fallback found no usable presentation entry.");
#endif
}

// Prepare resources on the worker when the device allows it.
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
    paint(bitmap.dc, snapshot);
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
#if defined(UDS_LE3_DIAGNOSTICS) || defined(UDS_SETTINGS_DIAGNOSTICS)
    if (trace) trace(chainFactory.target || chainFactory2.target ? "F11: DXGI factory capture enabled."
        : "F11: proxy refused the DXGI factory hooks.");
#endif
}

#if defined(UDS_LE3_DIAGNOSTICS) || defined(UDS_SETTINGS_DIAGNOSTICS)
void traceInGameSettings(void (*logger)(const char*)) { trace = logger; }
#endif

void requestInGameSettings(HWND window) noexcept { requested.store(window); }

bool inGameSettingsActive() noexcept { return visibleWindow.load(std::memory_order_relaxed) != nullptr; }

void pumpInGameSettings(ISharedProxyInterface& spi, InGameSettingsValues current,
    bool (*save)(InGameSettingsValues, InGameSettingsValues, void*), void* context) {
    const auto window = requested.exchange(nullptr);
    if (window && GetForegroundWindow() == window) {
        startInGameSettings(spi);
        probePresentation();
        const auto thread = GetWindowThreadProcessId(window, nullptr);
        if (inputThread != thread) {
            if (inputHook) UnhookWindowsHookEx(inputHook);
            inputHook = SetWindowsHookExW(WH_GETMESSAGE, inspectInput, nullptr, thread);
            inputThread = inputHook ? thread : 0;
        }
        std::lock_guard guard(menuMutex);
        if (menu.visible && menu.game == window) menu.saveRequested = true;
        else {
            menu = {window, current, current, 0, true};
            panelPixels.reset();
            ++revision;
#ifdef UDS_SETTINGS_DIAGNOSTICS
            frameChecks.store(0,std::memory_order_relaxed);
            if (trace) trace(inputHook ? "Menu input hook installed." : "Menu input hook failed.");
#endif
#if defined(UDS_LE3_DIAGNOSTICS) || defined(UDS_SETTINGS_DIAGNOSTICS)
            tracedFrame = false;
            if (trace) trace(presentationFound.load() ? "F11: opening; presentation hook installed."
                : "F11: opening; no presentation hook could be installed.");
#endif
            visibleWindow.store(window);
        }
    }
#ifdef UDS_SETTINGS_DIAGNOSTICS
    else if (window && trace) trace("Menu worker discarded request after the foreground window changed.");
#endif

    preparePendingPanel();
    Menu pending;
    {
        std::lock_guard guard(menuMutex);
        if (!menu.saveRequested) return;
        menu.saveRequested = false;
        pending = menu;
        menu.saving = true;
    }
    bool saved{};
    try { saved = save(pending.initial, pending.draft, context); } catch (...) {}
    std::lock_guard guard(menuMutex);
    if (saved) {
        visibleWindow.store(nullptr);
        menu = {};
        panelPixels.reset();
    }
    else { menu.saving = false; menu.error = true; }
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
    requested.store(nullptr);
    return true;
}
}
