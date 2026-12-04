#pragma once
#include "AsiLocale.hpp"

namespace menu_loc {
inline constexpr asi_locale::Translation russianStrings[]{
    {L"ASI Mod Settings", L"Настройки ASI-модов"},
    {L"Automatic", L"Автоматически"},
    {L"Back", L"Назад"},
    {L"Backspace returns to the list. On the list, it closes the menu.", L"Backspace — вернуться к списку; в списке — закрыть меню."},
    {L"Cancel key capture", L"Отмена назначения"},
    {L"Change key (%ls)", L"Сменить клавишу (%ls)"},
    {L"Choose a mod", L"Выберите мод"},
    {L"Close", L"Закрыть"},
    {L"Close the menu.", L"Закрыть меню."},
    {L"Commander", L"Коммандер"},
    {L"Could not save settings.", L"Не удалось сохранить настройки"},
    {L"Enter or Space activates the selected row. Left / Right changes a switch.", L"Enter или Пробел — выбор. Влево / Вправо — переключение."},
    {L"Enter selects. Arrow keys move or change a setting. Backspace returns. Esc closes the menu.", L"Enter — выбрать. Стрелки — перемещение и смена настройки. Backspace — назад. Esc — закрыть."},
    {L"Esc or the assigned menu key closes the menu. Backspace always returns from a page.", L"Esc или клавиша меню — закрыть. Backspace — назад со страницы."},
    {L"Key %02X", L"Клавиша %02X"},
    {L"Language", L"Язык"},
    {L"Language (%ls)", L"Язык (%ls)"},
    {L"Menu settings", L"Настройки меню"},
    {L"Menu shortcut", L"Клавиша меню"},
    {L"Move selection", L"Изменить выбор"},
    {L"Open / close menu", L"Открыть / закрыть меню"},
    {L"Open this mod's settings.", L"Открыть настройки мода."},
    {L"Press a key. Right-click or click this row again to cancel.", L"Нажмите клавишу. ПКМ или повторный клик — отмена."},
    {L"Press a key…", L"Нажмите клавишу…"},
    {L"Press the key you want to use.", L"Нажмите нужную клавишу."},
    {L"Print Screen", L"Print Screen"},
    {L"Select / change", L"Выбрать / изменить"},
    {L"Choose the language for ASI mods.", L"Выберите язык ASI-модов."},
    {L"Select a mod from the list to change its settings.", L"Выберите мод из списка, чтобы изменить его настройки."},
    {L"Select this row and press the key you want to open and close the menu.", L"Выберите строку и выберите клавишу открытия/закрытия меню."},
    {L"Settings", L"Настройки"},
    {L"Up / Down or NumPad 8 / 2 move between options.", L"Вверх / Вниз или NumPad 8 / 2 — навигация по пунктам."},
    {L"View the controls or change the menu shortcut.", L"Просмотр управления и смена горячей клавиши меню."},
};

inline const wchar_t* text(const wchar_t* english) {
    return asi_locale::translate(russianStrings, english);
}
} // namespace menu_loc
