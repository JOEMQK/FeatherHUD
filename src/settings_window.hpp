#pragma once
#include "hud.hpp"

namespace hud {
// The main window owns the state and processes these commands.
constexpr UINT settingsCommand = WM_APP + 20;
constexpr UINT settingsRefresh = WM_APP + 21;
constexpr UINT downloadId=42, uploadId=43, receivedId=44, sentId=45, networkMenuId=46;

class SettingsWindow {
    HWND hwnd{};
    HWND owner{};
    Settings settings;
    Snapshot snapshot;
    bool visible = true;
    bool active = true;
    bool networkPage = false;
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
    LRESULT message(UINT, WPARAM, LPARAM);
    void draw(HDC);
public:
    void show(HWND ownerWindow, const Settings&, const Snapshot&, bool overlayVisible, bool isActive);
    void update(const Settings&, const Snapshot&, bool overlayVisible, bool isActive);
    void close();
};
}
