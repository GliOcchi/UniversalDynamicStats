// Use the system pointer while the overlay is visible, even if gameplay
// normally clips it to a point or recenters it every frame.
struct MouseCapture {
    HWND window{};
    RECT previousClip{}, overlayClip{}, nextClip{};
    POINT gamePosition{};
    bool haveNextClip{}, clearNextClip{};

    bool begin(HWND game, const RECT& bounds,
               decltype(&GetClipCursor) getClip, decltype(&ClipCursor) setClip,
               decltype(&GetCursorPos) getPosition) {
        if (!game || !getClip(&previousClip) || !getPosition(&gamePosition) ||
            !setClip(&bounds)) return false;
        window = game;
        overlayClip = bounds;
        return true;
    }

    bool clip(const RECT* rect) {
        haveNextClip = true;
        clearNextClip = !rect;
        if (rect) nextClip = *rect;
        return true;
    }

    bool move(int x, int y) {
        gamePosition = {x, y};
        return true;
    }

    void end(HWND foreground, decltype(&GetClipCursor) getClip, decltype(&ClipCursor) setClip,
             decltype(&SetCursorPos) setPosition) {
        if (!window) return;
        RECT current{};
        // Another application can replace our clip after focus changes.
        if (getClip(&current) && EqualRect(&current, &overlayClip)) {
            if (foreground == window) {
                setClip(haveNextClip ? (clearNextClip ? nullptr : &nextClip) : &previousClip);
                // Gameplay may only read the cursor, without issuing a recenter.
                setPosition(gamePosition.x, gamePosition.y);
            } else setClip(nullptr);
        }
        *this = {};
    }
};

Hook cursorClipHook{"AssortedAsiMenu.ClipCursor"};
Hook cursorMoveHook{"AssortedAsiMenu.SetCursorPos"};
Hook cursorReadHook{"AssortedAsiMenu.GetCursorPos"};
bool mouseHooksReady{};
std::mutex mouseCaptureMutex;
MouseCapture mouseCapture;

bool mouseCaptureActive() {
    return mouseCapture.window && mouseCapture.window == GetForegroundWindow();
}

BOOL WINAPI clipGameCursor(const RECT* rect) {
    std::lock_guard guard(mouseCaptureMutex);
    if (mouseCaptureActive()) return mouseCapture.clip(rect);
    return reinterpret_cast<decltype(&ClipCursor)>(cursorClipHook.original)(rect);
}

BOOL WINAPI moveGameCursor(int x, int y) {
    std::lock_guard guard(mouseCaptureMutex);
    if (mouseCaptureActive()) return mouseCapture.move(x, y);
    return reinterpret_cast<decltype(&SetCursorPos)>(cursorMoveHook.original)(x, y);
}

BOOL WINAPI readGameCursor(POINT* point) {
    const auto original = reinterpret_cast<decltype(&GetCursorPos)>(cursorReadHook.original);
    std::lock_guard guard(mouseCaptureMutex);
    if (point && mouseCaptureActive()) {
        // The ImGui host and other ASIs still see the physical cursor.
        MEMORY_BASIC_INFORMATION region{};
        if (VirtualQuery(_ReturnAddress(), &region, sizeof(region)) &&
            region.AllocationBase == GetModuleHandleW(nullptr)) {
            *point = mouseCapture.gamePosition;
            return TRUE;
        }
    }
    return original(point);
}

void installMouseCapture(ISharedProxyInterface& spi) {
    mouseHooksReady = cursorClipHook.install(spi, reinterpret_cast<void*>(ClipCursor),
        reinterpret_cast<void*>(clipGameCursor)) &&
        cursorMoveHook.install(spi, reinterpret_cast<void*>(SetCursorPos), reinterpret_cast<void*>(moveGameCursor)) &&
        cursorReadHook.install(spi, reinterpret_cast<void*>(GetCursorPos), reinterpret_cast<void*>(readGameCursor));
}

bool updateMouseCapture(HWND game) {
    std::lock_guard guard(mouseCaptureMutex);
    if (!mouseHooksReady) return false;
    const auto setClip = reinterpret_cast<decltype(&ClipCursor)>(cursorClipHook.original);
    const auto setPos = reinterpret_cast<decltype(&SetCursorPos)>(cursorMoveHook.original);
    const auto getPos = reinterpret_cast<decltype(&GetCursorPos)>(cursorReadHook.original);
    const auto foreground = GetForegroundWindow();
    RECT bounds{};
    POINT origin{};
    if (game != foreground || !GetClientRect(game, &bounds) || IsRectEmpty(&bounds) ||
        !ClientToScreen(game, &origin)) game = nullptr;
    if (game) {
        OffsetRect(&bounds, origin.x, origin.y);
        const auto x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const RECT screen{x, y, x + GetSystemMetrics(SM_CXVIRTUALSCREEN), y + GetSystemMetrics(SM_CYVIRTUALSCREEN)};
        if (!IntersectRect(&bounds, &bounds, &screen)) game = nullptr;
    }
    if (mouseCapture.window != game) mouseCapture.end(foreground, GetClipCursor, setClip, setPos);
    if (!game) return false;
    if (!mouseCapture.window)
        return mouseCapture.begin(game, bounds, GetClipCursor, setClip, getPos);
    if (!EqualRect(&mouseCapture.overlayClip, &bounds) && setClip(&bounds)) mouseCapture.overlayClip = bounds;
    return true;
}

void syncMenuMouse() {
    std::lock_guard guard(menuMutex);
    menu.ownsCursor = updateMouseCapture(menu.visible && menu.imguiDrawn ? menu.game : nullptr);
    requestNativePointer(menu.ownsCursor ? menu.game : nullptr);
    if (menu.ownsCursor) {
        menu.rawCursor = false;
        menu.rawMotion = {};
    }
}
