// The window thread owns cursor visibility. Rendering only reads its position.
struct NativeCursorVisibility {
    unsigned increments{};

    void show(bool alreadyVisible, decltype(&ShowCursor) set = ShowCursor) {
        if (alreadyVisible) return;
        constexpr unsigned maxAdjustment = 32;
        while (increments < maxAdjustment) {
            ++increments;
            if (set(TRUE) >= 0) break;
        }
    }

    void restore(decltype(&ShowCursor) set = ShowCursor) {
        // Undo only the visibility increments made by this menu.
        while (increments) {
            set(FALSE);
            --increments;
        }
    }
};

std::atomic<HWND> nativePointerWanted{}, nativePointerWindow{};
std::atomic<unsigned> nativePointerCallbacks{};
struct NativePointerDispatch {
    NativePointerDispatch() { ++nativePointerCallbacks; }
    ~NativePointerDispatch() { --nativePointerCallbacks; }
};

NativeCursorVisibility nativeVisibility;
HCURSOR savedGameCursor{};

UINT nativePointerMessage() {
    static const UINT message = RegisterWindowMessageW(L"AssortedAsiMenu.NativePointer.1");
    return message;
}

bool wantsNativePointer(HWND window) {
    return window && nativePointerWanted.load() == window && GetForegroundWindow() == window;
}

void showNativeArrow() {
    static const auto arrow = LoadCursor(nullptr, IDC_ARROW);
    if (!arrow) return;
    SetCursor(arrow);
    CURSORINFO info{sizeof(info)};
    nativeVisibility.show(GetCursorInfo(&info) && (info.flags & CURSOR_SHOWING));
}

constexpr UINT_PTR nativePointerSubclass = 1;
LRESULT CALLBACK nativePointerWindowProc(HWND window, UINT msg, WPARAM wparam, LPARAM lparam,
                                         UINT_PTR id, DWORD_PTR) {
    const NativePointerDispatch dispatch;
    const auto control = nativePointerMessage();
    if (msg == WM_NCDESTROY || msg == WM_KILLFOCUS || (msg == WM_ACTIVATEAPP && !wparam) ||
        (msg == control && !wantsNativePointer(window))) {
        auto wanted = window;
        nativePointerWanted.compare_exchange_strong(wanted, nullptr);
        nativeVisibility.restore();
        if (GetForegroundWindow() == window) SetCursor(savedGameCursor);
        savedGameCursor = nullptr;
        if (RemoveWindowSubclass(window, nativePointerWindowProc, id) || msg == WM_NCDESTROY)
            nativePointerWindow.store(nullptr);
        if (msg == control) return 0;
    } else if (msg == WM_SETCURSOR && LOWORD(lparam) == HTCLIENT && wantsNativePointer(window)) {
        showNativeArrow();
        return TRUE;
    } else if (msg == control) {
        return 0;
    }
    return DefSubclassProc(window, msg, wparam, lparam);
}

bool handleNativePointerCommand(const MSG& message) {
    const auto control = nativePointerMessage();
    if (!control || message.message != control) return false;
    const NativePointerDispatch dispatch;
    const auto window = message.hwnd;
    const auto installed = nativePointerWindow.load();
    if (wantsNativePointer(window) && !installed) {
        if (SetWindowSubclass(window, nativePointerWindowProc, nativePointerSubclass, 0)) {
            savedGameCursor = GetCursor();
            nativePointerWindow.store(window);
            if (wantsNativePointer(window)) showNativeArrow();
            else SendMessageW(window, control, 0, 0);
        }
    } else if (window && installed == window && !wantsNativePointer(window)) {
        SendMessageW(window, control, 0, 0);
    }
    return true;
}

void requestNativePointer(HWND game) {
    const auto control = nativePointerMessage();
    if (!control) return;
    const auto previous = nativePointerWanted.exchange(game);
    if (previous == game) return;
    if (previous) PostMessageW(previous, control, 0, 0);
    if (game && !PostMessageW(game, control, 0, 0)) {
        auto pending = game;
        nativePointerWanted.compare_exchange_strong(pending, nullptr);
    }
}

bool releaseNativePointer() {
    requestNativePointer(nullptr);
    const auto window = nativePointerWindow.load();
    if (window) {
        DWORD_PTR ignored{};
        SendMessageTimeoutW(window, nativePointerMessage(), 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 100, &ignored);
    }
    return !nativePointerWindow.load() && nativePointerCallbacks.load() == 0;
}
