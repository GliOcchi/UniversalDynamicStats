// Gameplay can poll the mouse without sending a window message to the overlay.
std::atomic<HWND> mouseInputOwner{};
std::atomic<unsigned> mouseInputSession{};
// A cursor restore and the game's next input read can occur on different threads.
// Give Windows time to deliver the movement from restoring the cursor and clip.
constexpr ULONGLONG mouseHandoffMs = 40;
std::atomic<ULONGLONG> mouseHandoffUntil{};
std::atomic<HWND> mouseHandoffWindow{};
Hook rawMouseBufferHook{"AssortedAsiMenu.RawMouseBuffer"};
Hook mouseStateHooks[]{{"AssortedAsiMenu.MouseState"}, {"AssortedAsiMenu.MouseStateAlt"}};
Hook mouseDataHooks[]{{"AssortedAsiMenu.MouseData"}, {"AssortedAsiMenu.MouseDataAlt"}};
bool triedDirectMouse{};

bool ownsGameplayMouse() {
    const auto owner = mouseInputOwner.load(std::memory_order_relaxed);
    return owner && owner == GetForegroundWindow();
}

bool settlingGameplayMouse() {
    const auto window = mouseHandoffWindow.load();
    return window && window == GetForegroundWindow() && GetTickCount64() < mouseHandoffUntil.load();
}

void muteRawMouse(PRAWINPUT data, UINT bytes, UINT count, bool movementOnly = false) {
    auto* cursor = reinterpret_cast<BYTE*>(data);
    for (UINT i = 0; i < count && bytes >= sizeof(RAWINPUTHEADER); ++i) {
        auto* record = reinterpret_cast<PRAWINPUT>(cursor);
        if (record->header.dwSize < sizeof(RAWINPUTHEADER) || record->header.dwSize > bytes) break;
        if (record->header.dwType == RIM_TYPEMOUSE &&
            record->header.dwSize >= offsetof(RAWINPUT, data.mouse) + sizeof(RAWMOUSE)) {
            auto& mouse = record->data.mouse;
            if (movementOnly) {
                mouse.lLastX = mouse.lLastY = 0;
                mouse.usFlags &= ~(MOUSE_MOVE_ABSOLUTE | MOUSE_VIRTUAL_DESKTOP);
            } else mouse = {};
        }
        const auto stride = (static_cast<size_t>(record->header.dwSize) + alignof(RAWINPUT) - 1) & ~(alignof(RAWINPUT) - 1);
        if (stride > bytes) break;
        bytes -= static_cast<UINT>(stride);
        cursor += stride;
    }
}

UINT WINAPI readGameplayRawMouse(PRAWINPUT data, PUINT size, UINT headerSize) {
    const auto original = reinterpret_cast<decltype(&GetRawInputBuffer)>(rawMouseBufferHook.original);
    const auto bytes = data && size ? *size : 0;
    const bool settling = bytes && settlingGameplayMouse();
    const auto result = original(data, size, headerSize);
    if (result && result != static_cast<UINT>(-1) && bytes) {
        if (ownsGameplayMouse()) muteRawMouse(data, bytes, result);
        else if (settling || settlingGameplayMouse()) muteRawMouse(data, bytes, result, true);
    }
    return result;
}

using MouseState = HRESULT (STDMETHODCALLTYPE*)(IUnknown*, DWORD, void*);
using MouseData = HRESULT (STDMETHODCALLTYPE*)(IUnknown*, DWORD, DIDEVICEOBJECTDATA*, DWORD*, DWORD);

bool isMouseDevice(IUnknown* device) {
    // GetCapabilities has the same signature and slot on the A and W interfaces.
    using GetCapabilities = HRESULT (STDMETHODCALLTYPE*)(IUnknown*, DIDEVCAPS*);
    const auto methods = *reinterpret_cast<void***>(device);
    const auto capabilities = reinterpret_cast<GetCapabilities>(methods[3]);
    DIDEVCAPS caps{};
    caps.dwSize = sizeof(caps);
    return SUCCEEDED(capabilities(device, &caps)) && GET_DIDEVICE_TYPE(caps.dwDevType) == DI8DEVTYPE_MOUSE;
}

struct AbsoluteMousePosition {
    IUnknown* device{};
    unsigned session{};
    std::array<LONG, 3> axes{};

    void hold(IUnknown* current, unsigned menuSession, void* output, DWORD size, bool movementOnly = false) {
        static_assert(offsetof(DIMOUSESTATE, rgbButtons) == sizeof(LONG) * 3);
        constexpr auto buttonOffset = offsetof(DIMOUSESTATE, rgbButtons);
        if (device != current || session != menuSession) {
            device = current;
            session = menuSession;
            std::memcpy(axes.data(), output, buttonOffset);
        } else {
            std::memcpy(output, axes.data(), movementOnly ? sizeof(LONG) * 2 : buttonOffset);
        }
        if (!movementOnly) std::memset(static_cast<BYTE*>(output) + buttonOffset, 0, size - buttonOffset);
    }
};

bool usesRelativeAxes(IUnknown* device) {
    using GetProperty = HRESULT (STDMETHODCALLTYPE*)(IUnknown*, REFGUID, DIPROPHEADER*);
    const auto methods = *reinterpret_cast<void***>(device);
    const auto getProperty = reinterpret_cast<GetProperty>(methods[5]);
    DIPROPDWORD mode{};
    mode.diph.dwSize = sizeof(mode);
    mode.diph.dwHeaderSize = sizeof(mode.diph);
    mode.diph.dwHow = DIPH_DEVICE;
    return FAILED(getProperty(device, DIPROP_AXISMODE, &mode.diph)) || mode.dwData == DIPROPAXISMODE_REL;
}

template<unsigned index>
HRESULT STDMETHODCALLTYPE readMouseState(IUnknown* device, DWORD size, void* output) {
    const auto original = reinterpret_cast<MouseState>(mouseStateHooks[index].original);
    const bool settling = settlingGameplayMouse();
    const auto result = original(device, size, output);
    if (FAILED(result) || !output || (size != sizeof(DIMOUSESTATE) && size != sizeof(DIMOUSESTATE2))) return result;
    const bool muted = ownsGameplayMouse();
    if ((muted || settling || settlingGameplayMouse()) && isMouseDevice(device)) {
        if (usesRelativeAxes(device)) std::memset(output, 0, muted ? size : sizeof(LONG) * 2);
        else {
            thread_local AbsoluteMousePosition position;
            position.hold(device, mouseInputSession.load(std::memory_order_relaxed), output, size, !muted);
        }
    }
    return result;
}

DWORD keepBufferedMouseButtonsAndWheel(DIDEVICEOBJECTDATA* events, DWORD count) {
    const auto kept = std::remove_if(events, events + count, [](const auto& event) {
        return event.dwOfs == DIMOFS_X || event.dwOfs == DIMOFS_Y;
    });
    return static_cast<DWORD>(kept - events);
}

HRESULT discardBufferedMouse(MouseData read, IUnknown* device, DWORD size, DWORD& count) {
    // The game can stop reading as soon as we return zero events. Discard
    // the entire queue, even when the caller only requests one item.
    DWORD discarded = INFINITE;
    const auto result = read(device, size, nullptr, &discarded, 0);
    if (FAILED(result)) return result;
    count = 0;
    return DI_OK;
}

template<unsigned index>
HRESULT STDMETHODCALLTYPE readMouseData(IUnknown* device, DWORD size, DIDEVICEOBJECTDATA* data, DWORD* count, DWORD flags) {
    const auto original = reinterpret_cast<MouseData>(mouseDataHooks[index].original);
    if (count && ownsGameplayMouse() && isMouseDevice(device))
        return discardBufferedMouse(original, device, size, *count);
    const bool settling = count && data && settlingGameplayMouse();
    const auto result = original(device, size, data, count, flags);
    if (FAILED(result)) return result;
    if (count && data && size == sizeof(*data) && (settling || settlingGameplayMouse()) && isMouseDevice(device))
        *count = keepBufferedMouseButtonsAndWheel(data, *count);
    return result;
}

template<class Factory, class Device>
void observeMouseDevice(ISharedProxyInterface& spi, decltype(&DirectInput8Create) create, REFIID iid) {
    ComPtr<Factory> factory;
    if (FAILED(create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, iid,
            reinterpret_cast<void**>(factory.GetAddressOf()), nullptr))) return;
    ComPtr<Device> mouse;
    if (FAILED(factory->CreateDevice(GUID_SysMouse, &mouse, nullptr))) return;
    void** methods = *reinterpret_cast<void***>(mouse.Get());
    if (methods[9] && methods[9] != mouseStateHooks[0].target) {
        if (!mouseStateHooks[0].target) mouseStateHooks[0].install(spi, methods[9], reinterpret_cast<void*>(&readMouseState<0>));
        else if (!mouseStateHooks[1].target) mouseStateHooks[1].install(spi, methods[9], reinterpret_cast<void*>(&readMouseState<1>));
    }
    if (methods[10] && methods[10] != mouseDataHooks[0].target) {
        if (!mouseDataHooks[0].target) mouseDataHooks[0].install(spi, methods[10], reinterpret_cast<void*>(&readMouseData<0>));
        else if (!mouseDataHooks[1].target) mouseDataHooks[1].install(spi, methods[10], reinterpret_cast<void*>(&readMouseData<1>));
    }
}

void installGameplayMouse(ISharedProxyInterface& spi) {
    if (!rawMouseBufferHook.target)
        rawMouseBufferHook.install(spi, reinterpret_cast<void*>(GetRawInputBuffer), reinterpret_cast<void*>(readGameplayRawMouse));

    const auto dinput = GetModuleHandleW(L"dinput8.dll");
    if (triedDirectMouse || !dinput) return;
    triedDirectMouse = true;
    const auto create = reinterpret_cast<decltype(&DirectInput8Create)>(GetProcAddress(dinput, "DirectInput8Create"));
    if (!create) return;
    observeMouseDevice<IDirectInput8W, IDirectInputDevice8W>(spi, create, IID_IDirectInput8W);
    observeMouseDevice<IDirectInput8A, IDirectInputDevice8A>(spi, create, IID_IDirectInput8A);
}

bool stopGameplayMouse(ISharedProxyInterface& spi) {
    mouseInputOwner.store(nullptr, std::memory_order_relaxed);
    bool removed = rawMouseBufferHook.remove(spi);
    for (auto& hook : mouseStateHooks) removed = hook.remove(spi) && removed;
    for (auto& hook : mouseDataHooks) removed = hook.remove(spi) && removed;
    if (removed) triedDirectMouse = false;
    return removed;
}

