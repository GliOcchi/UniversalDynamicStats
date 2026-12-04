// The shared host owns input, persistence and provider selection.
enum class PanelAction { None, Option, Page, Close };
struct PanelCommand {
    PanelAction action{};
    int index{};
};

std::mutex imguiMutex;

struct ImGuiScope {
    ImGuiContext* previous = ImGui::GetCurrentContext();
    explicit ImGuiScope(ImGuiContext* context) { ImGui::SetCurrentContext(context); }
    ~ImGuiScope() { ImGui::SetCurrentContext(previous); }
};

std::string utf8(const wchar_t* text) {
    if (!*text) return {};
    const auto length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (length <= 1) return {};
    std::string result(length, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), length, nullptr, nullptr);
    result.pop_back();
    return result;
}

ImVec4 guiColor(COLORREF color, float alpha = 1.0f) {
    return {GetRValue(color) / 255.0f, GetGValue(color) / 255.0f, GetBValue(color) / 255.0f, alpha};
}

void guiDescription(const std::wstring& description) {
    if (description.empty()) return;
    const auto message = utf8(description.c_str());
    ImGui::PushStyleColor(ImGuiCol_Text, guiColor(colors.hint));
    ImGui::TextWrapped("%s", message.c_str());
    ImGui::PopStyleColor();
}

PanelCommand menuWidgets(const Menu& snapshot, ImVec2 available, bool interactive, ImTextureID icon = 0) {
    const ImVec2 windowSize{(std::min)(650.0f, available.x - 32), (std::min)(350.0f, available.y - 32)};
    ImGui::SetNextWindowPos({16, 16}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(windowSize, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({(std::min)(460.0f, windowSize.x), (std::min)(230.0f, windowSize.y)}, windowSize);
    bool opened = true;
    PanelCommand command;
    if (ImGui::Begin(utf8(menu_loc::text(L"ASI Mod Settings")).c_str(), &opened, ImGuiWindowFlags_NoCollapse)) {
        if (icon) {
            const auto position = ImGui::GetWindowPos();
            const auto fontSize = ImGui::GetFontSize();
            const auto padding = ImGui::GetStyle().FramePadding;
            const auto side = fontSize + 2;
            const auto x = position.x + ImGui::GetWindowWidth() - fontSize - 3 * padding.x - side;
            const auto y = position.y + (fontSize + 2 * padding.y - side) * 0.5f;
            auto* draw = ImGui::GetWindowDrawList();
            draw->PushClipRectFullScreen();
            draw->AddImage(icon, {x, y}, {x + side, y + side});
            draw->PopClipRect();
        }
        ImGui::BeginDisabled(snapshot.saving);
        const float sidebarWidth = (std::min)(208.0f, ImGui::GetContentRegionAvail().x * 0.36f);
        if (ImGui::BeginChild("Mods", {sidebarWidth, 0}, ImGuiChildFlags_Borders)) {
            for (int index = 0; index < static_cast<int>(snapshot.providers.size()); ++index) {
                const auto& item = snapshot.providers[index];
                const auto title = utf8(item.data.title);
                const bool commander = std::wcscmp(item.data.id, L"normandy-dialogue-alerts") == 0;
                ImGui::PushID(index);
                const bool current = snapshot.nav.page == index ||
                    (snapshot.nav.page == -1 && snapshot.nav.selected == index);
                if (ImGui::Selectable(commander ? utf8(menu_loc::text(L"Commander")).c_str() : title.c_str(), current)) {
                    command = {PanelAction::Page, index};
                }
                if (commander && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", title.c_str());
                ImGui::PopID();
            }
            ImGui::Separator();
            if (ImGui::Selectable(utf8(menu_loc::text(L"Menu settings")).c_str(), snapshot.settings() ||
                (snapshot.nav.page == -1 && snapshot.nav.selected == static_cast<int>(snapshot.providers.size()))))
                command = {PanelAction::Page, settingsPage};
        }
        ImGui::EndChild();
        ImGui::SameLine();

        if (ImGui::BeginChild("Settings", {0, 0}, ImGuiChildFlags_Borders)) {
            if (const auto* provider = snapshot.provider()) {
                const auto title = utf8(provider->data.title);
                ImGui::TextWrapped("%s", title.c_str());
                guiDescription(provider->description);
                ImGui::Spacing();
                ImGui::Separator();
                for (unsigned row = 0; row < provider->data.count; ++row) {
                    const auto name = utf8(provider->data.labels[row]);
                    ImGui::PushID(static_cast<int>(row));
                    if (snapshot.nav.selected == row)
                        ImGui::PushStyleColor(ImGuiCol_Text, guiColor(colors.accent));
                    bool on = (snapshot.values & (1u << row)) != 0;
                    const bool pressed = (provider->actions & (1u << row)) != 0
                        ? ImGui::Button(name.c_str()) : ImGui::Checkbox(name.c_str(), &on);
                    if (snapshot.nav.selected == row) ImGui::PopStyleColor();
                    if (pressed) command = {PanelAction::Option, static_cast<int>(row)};
                    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort) && !provider->descriptions[row].empty()) {
                        ImGui::BeginTooltip();
                        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 320);
                        guiDescription(provider->descriptions[row]);
                        ImGui::PopTextWrapPos();
                        ImGui::EndTooltip();
                    }
                    ImGui::PopID();
                }
                ImGui::Spacing();
                const bool saveSelected = snapshot.nav.selected == provider->data.count;
                if (saveSelected) ImGui::PushStyleColor(ImGuiCol_Text, guiColor(colors.accent));
                if (ImGui::Button(utf8(menu_loc::text(L"Close")).c_str())) command = {PanelAction::Close};
                if (saveSelected) ImGui::PopStyleColor();
            } else if (snapshot.settings()) {
                ImGui::TextUnformatted(utf8(menu_loc::text(L"Menu shortcut")).c_str());
                wchar_t key[40]{};
                shortcutName(snapshot.shortcut, key);
                const auto label = snapshot.capturing ? std::string(utf8(menu_loc::text(L"Cancel key capture"))) : utf8(asi_locale::with(menu_loc::text(L"Change key (%ls)"), L"%ls", key).c_str());
                if (snapshot.nav.selected == 0) ImGui::PushStyleColor(ImGuiCol_Text, guiColor(colors.accent));
                if (ImGui::Button(label.c_str())) command = {PanelAction::Option, 0};
                if (snapshot.nav.selected == 0) ImGui::PopStyleColor();
                if (snapshot.capturing) guiDescription(menu_loc::text(L"Press the key you want to use."));
                ImGui::Spacing();
                const auto language = utf8(asi_locale::with(menu_loc::text(L"Language (%ls)"), L"%ls",
                    languageName(snapshot.language)).c_str()) + (snapshot.languageOpen ? "  ▲" : "  ▼") + "###Language";
                if (snapshot.nav.selected == languageRow) ImGui::PushStyleColor(ImGuiCol_Text, guiColor(colors.accent));
                if (ImGui::Button(language.c_str()) && !snapshot.capturing)
                    command = {PanelAction::Option, languageRow};
                if (snapshot.nav.selected == languageRow) ImGui::PopStyleColor();
                if (snapshot.languageOpen) {
                    ImGui::Indent();
                    for (int index = 0; index < languageCount; ++index) {
                        ImGui::PushID(index);
                        if (ImGui::Selectable(utf8(languageName(languages[index])).c_str(),
                            snapshot.languageFocus == index))
                            command = {PanelAction::Option, firstLanguageOption + index};
                        ImGui::PopID();
                    }
                    ImGui::Unindent();
                }
                if (snapshot.nav.selected == languageRow)
                    guiDescription(menu_loc::text(L"Choose the language for ASI mods."));
                ImGui::Spacing();
                ImGui::Separator();
                guiDescription(menu_loc::text(L"Enter selects. Arrow keys move or change a setting. Backspace returns. Esc closes the menu."));
            } else {
                ImGui::TextUnformatted(utf8(menu_loc::text(L"Choose a mod")).c_str());
                guiDescription(menu_loc::text(L"Select a mod from the list to change its settings."));
            }
            if (snapshot.error) ImGui::TextColored({1.0f, 0.55f, 0.47f, 1.0f}, "%s",
                utf8(menu_loc::text(L"Could not save settings.")).c_str());
        }
        ImGui::EndChild();
        ImGui::EndDisabled();
    }
    ImGui::End();
    if (!opened && interactive && !snapshot.saving) command = {PanelAction::Close};
    return command;
}

ComPtr<ID3D11ShaderResourceView> loadHeaderIcon(ID3D11Device& device, HICON icon) {
    if (!icon) return {};
    Bitmap bitmap;
    if (!bitmap.pixels || !bitmap.previous) return {};

    // Draw both backgrounds to recover alpha for old mask-based icons too.
    const auto capture = [&](COLORREF background, auto& pixels) {
        fill(bitmap.dc, {0, 0, headerIconSize, headerIconSize}, background);
        if (!DrawIconEx(bitmap.dc, 0, 0, icon, headerIconSize, headerIconSize, 0, nullptr, DI_NORMAL)) return false;
        GdiFlush();
        const auto* source = static_cast<const BYTE*>(bitmap.pixels);
        for (int y = 0; y < headerIconSize; ++y)
            std::memcpy(pixels.data() + y * headerIconSize * 4, source + y * panelWidth * 4, headerIconSize * 4);
        return true;
    };
    std::array<BYTE, headerIconSize * headerIconSize * 4> black{}, white{};
    if (!capture(RGB(0, 0, 0), black) || !capture(RGB(255, 255, 255), white)) return {};
    for (size_t i = 0; i < black.size(); i += 4) {
        const int transparent = (std::max)({0, white[i] - black[i], white[i+1] - black[i+1], white[i+2] - black[i+2]});
        const int alpha = 255 - transparent;
        for (size_t channel = 0; channel < 3; ++channel)
            black[i+channel] = alpha > 0 ? static_cast<BYTE>((std::min)(255, (black[i+channel] * 255 + alpha / 2) / alpha)) : 0;
        black[i+3] = static_cast<BYTE>(alpha);
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = desc.Height = headerIconSize;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA data{black.data(), headerIconSize * 4, 0};
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11ShaderResourceView> view;
    if (SUCCEEDED(device.CreateTexture2D(&desc, &data, &texture)))
        device.CreateShaderResourceView(texture.Get(), nullptr, &view);
    return view;
}

void applyPanelPalette(ImGuiStyle& style, const Palette& palette) {
    style.Colors[ImGuiCol_Text] = guiColor(palette.text);
    style.Colors[ImGuiCol_TextDisabled] = guiColor(palette.hint);
    style.Colors[ImGuiCol_WindowBg] = guiColor(palette.background);
    style.Colors[ImGuiCol_ChildBg] = guiColor(palette.surface);
    style.Colors[ImGuiCol_PopupBg] = guiColor(palette.surface);
    style.Colors[ImGuiCol_Border] = guiColor(palette.border);
    style.Colors[ImGuiCol_Separator] = guiColor(palette.border);
    style.Colors[ImGuiCol_FrameBg] = guiColor(palette.field);
    style.Colors[ImGuiCol_FrameBgHovered] = guiColor(palette.selection);
    style.Colors[ImGuiCol_FrameBgActive] = guiColor(palette.selection);
    style.Colors[ImGuiCol_TitleBg] = guiColor(palette.title);
    style.Colors[ImGuiCol_TitleBgActive] = guiColor(palette.title);
    style.Colors[ImGuiCol_TitleBgCollapsed] = guiColor(palette.title);
    style.Colors[ImGuiCol_CheckMark] = guiColor(palette.accent);
    style.Colors[ImGuiCol_Header] = guiColor(palette.selection);
    style.Colors[ImGuiCol_HeaderHovered] = guiColor(palette.accent, 0.28f);
    style.Colors[ImGuiCol_HeaderActive] = guiColor(palette.accent, 0.35f);
    style.Colors[ImGuiCol_Button] = guiColor(palette.selection);
    style.Colors[ImGuiCol_ButtonHovered] = guiColor(palette.accent, 0.28f);
    style.Colors[ImGuiCol_ButtonActive] = guiColor(palette.accent, 0.35f);
    style.Colors[ImGuiCol_ResizeGrip] = guiColor(palette.accent, 0.32f);
    style.Colors[ImGuiCol_ResizeGripHovered] = guiColor(palette.accent, 0.70f);
    style.Colors[ImGuiCol_ResizeGripActive] = guiColor(palette.accent);
}

static ImFont* loadPanelFont(ImGuiIO& io) {
    wchar_t windows[MAX_PATH]{};
    const auto count = GetWindowsDirectoryW(windows, ARRAYSIZE(windows));
    if (count && count < ARRAYSIZE(windows)) {
        const auto fonts = std::wstring(windows, count) + L"/Fonts/";
        for (const auto* filename : {L"segoeui.ttf", L"tahoma.ttf", L"arial.ttf"}) {
            const auto path = fonts + filename;
            if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
                if (auto* font = io.Fonts->AddFontFromFileTTF(utf8(path.c_str()).c_str(), 16.0f)) return font;
            }
        }
    }
    return io.Fonts->AddFontDefault();
}

class ImGuiPanel {
    ComPtr<ID3D11ShaderResourceView> titleIcon;
    ImGuiContext* context{};
    bool backend{};
    bool ready{};
    bool buttonDown{}, usedRaw{};
    unsigned session{};
    ImVec2 cursor{55, 74};
    POINT rawSeen{};
    ULONGLONG lastFrame{};

public:
    ~ImGuiPanel() {
        if (!context) return;
        std::lock_guard guard(imguiMutex);
        const auto previous = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(context);
        if (backend) ImGui_ImplDX11_Shutdown();
        ImGui::DestroyContext(context);
        ImGui::SetCurrentContext(previous == context ? nullptr : previous);
    }

    bool prepare(ID3D11Device* device, ID3D11DeviceContext* target, HICON icon) {
        std::lock_guard guard(imguiMutex);
        ImGuiScope restore(ImGui::GetCurrentContext());
        context = ImGui::CreateContext();
        auto& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        loadPanelFont(io);
        auto& style = ImGui::GetStyle();
        ImGui::StyleColorsDark();
        style.WindowRounding = 4;
        style.ChildRounding = 3;
        style.FrameRounding = 3;
        style.FramePadding = {7, 4};
        style.ItemSpacing = {8, 8};
        style.FontSizeBase = 16;
        applyPanelPalette(style, colors);
        titleIcon = loadHeaderIcon(*device, icon);
        backend = ImGui_ImplDX11_Init(device, target);
        ready = backend && ImGui_ImplDX11_CreateDeviceObjects();
        return ready;
    }

    bool frame(ID3D11DeviceContext& target, ID3D11RenderTargetView* view, const Menu& snapshot,
               float width, float height, PanelCommand& command) {
        if (!ready || width < 320 || height < 240) return false;
        std::unique_lock access(imguiMutex, std::try_to_lock);
        if (!access) return false;
        ImGuiScope current(context);
        auto& io = ImGui::GetIO();
        const float scale = (std::min)({width / 700.0f, height / 425.0f, (std::max)(0.8f, height / 1080.0f)});
        io.DisplaySize = {width / scale, height / scale};
        io.DisplayFramebufferScale = {scale, scale};
        const auto now = GetTickCount64();
        io.DeltaTime = lastFrame ? (std::clamp)((now - lastFrame) / 1000.0f, 0.001f, 0.10f) : 1.0f / 60;
        lastFrame = now;
        const bool active = snapshot.game && snapshot.game == GetForegroundWindow();
        if (session != snapshot.session) {
            session = snapshot.session;
            rawSeen = {};
            cursor = {55, 74};
            buttonDown = usedRaw = false;
            io.ClearInputKeys();
            io.ClearInputMouse();
        }
        io.AddFocusEvent(active);
        const bool relativeMouse = snapshot.rawCursor && !snapshot.ownsCursor;
        if (active && relativeMouse) {
            if (!usedRaw) cursor = {55, 74};
            usedRaw = true;
            cursor.x = (std::clamp)(cursor.x + (snapshot.rawMotion.x - rawSeen.x) / scale, 0.0f, io.DisplaySize.x - 1);
            cursor.y = (std::clamp)(cursor.y + (snapshot.rawMotion.y - rawSeen.y) / scale, 0.0f, io.DisplaySize.y - 1);
        } else if (active) {
            RECT client{};
            POINT point{};
            if (GetClientRect(snapshot.game, &client) && client.right > 0 && client.bottom > 0 &&
                GetCursorPos(&point) && ScreenToClient(snapshot.game, &point))
                cursor = {point.x * io.DisplaySize.x / client.right, point.y * io.DisplaySize.y / client.bottom};
        }
        rawSeen = snapshot.rawMotion;
        const bool pressed = active && (snapshot.mousePress || (GetAsyncKeyState(VK_LBUTTON) & 0x8000));
        io.AddMousePosEvent(active ? cursor.x : -FLT_MAX, active ? cursor.y : -FLT_MAX);
        if (pressed != buttonDown) io.AddMouseButtonEvent(0, pressed);
        buttonDown = pressed;
        if (active && snapshot.wheel) io.AddMouseWheelEvent(0, snapshot.wheel / static_cast<float>(WHEEL_DELTA));
        CURSORINFO systemCursor{sizeof(CURSORINFO)};
        io.MouseDrawCursor = active && (relativeMouse || !GetCursorInfo(&systemCursor) ||
            !(systemCursor.flags & CURSOR_SHOWING));
        ImGui_ImplDX11_NewFrame();
        ImGui::NewFrame();
        command = menuWidgets(snapshot, io.DisplaySize, active, reinterpret_cast<ImTextureID>(titleIcon.Get()));
        ImGui::Render();
        target.OMSetRenderTargets(1, &view, nullptr);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        return true;
    }
};

