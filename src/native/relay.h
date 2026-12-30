// Shared declarations for the native host. Product logic lives in ../*.blood.
#pragma once
#undef _DLL // Link the C++ runtime statically, so the exe runs on a clean PC.
#ifndef UNICODE
#define UNICODE
#define _UNICODE
#endif
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <stdint.h>
#include <algorithm>
#include <string>
#include <vector>

#define DEVRELAY_VERSION "0.3.0" // The build checks that package.blood says the same.
#define DEVRELAY_RELEASES L"https://github.com/tanmaydev56/DevRelay/releases/latest"

// ---- Implemented in Blood ----
extern "C" {
int32_t relay_profile_encode(const uint8_t*, size_t, const uint8_t*, size_t, const uint8_t*, size_t, uint32_t, uint8_t*, size_t);
int32_t relay_profile_field(const uint8_t*, size_t, uint32_t, uint8_t*, size_t);
int32_t relay_profile_actions(const uint8_t*, size_t);
int32_t relay_search_score(const uint8_t*, size_t, const uint8_t*, size_t, const uint8_t*, size_t);
int32_t relay_spring(float*, float*, float, float, float, float);
int32_t relay_git_summary(const uint8_t*, size_t, uint8_t*, size_t, uint32_t*, uint32_t*);
int32_t relay_project_stack(uint32_t, uint8_t*, size_t);
int32_t relay_server_kind(const uint8_t*, size_t, uint32_t);
int32_t relay_update_newer(const uint8_t*, size_t, const uint8_t*, size_t);
}

enum : unsigned { OPEN_EDITOR = 1, OPEN_TERMINAL = 2, OPEN_EXPLORER = 4 };
enum : UINT {
    WM_RELAY_TRAY = WM_APP + 1,
    WM_RELAY_GIT,      // lParam: GitResult*
    WM_RELAY_SERVERS,  // lParam: std::vector<Server>*
    WM_RELAY_LOOK,     // lParam: Picture* (glass.h)
    WM_RELAY_UPDATE,   // wParam: 1 if GitHub answered; lParam: std::wstring*, a newer version or empty
    WM_RELAY_ACTIVATE, // wParam: element id
};

struct Profile {
    int uid = 0;
    std::wstring file, name, root, command, stack;
    unsigned mask = OPEN_EDITOR | OPEN_TERMINAL;
    bool exists = true; // The folder is on disk.
};

struct GitResult {
    int uid = 0, revision = 0, changed = -1;
    uint32_t ahead = 0, behind = 0;
    std::wstring root, branch; // An empty branch means: not a repository.
};

struct Server {
    unsigned port = 0;
    DWORD pid = 0;
    bool web = false;
    std::wstring process;
};

// ---- platform.cpp ----
std::string utf8(const std::wstring&);
std::wstring wide(const char*, int length = -1);
std::wstring lower(std::wstring);
bool local_folder(const std::wstring&);
std::wstring tidy_folder(const std::wstring&);
bool store_open();
std::vector<Profile> store_load();
bool store_save(Profile&); // Assigns a file name to a new profile.
bool store_remove(const Profile&);
void store_touch(const Profile&);
bool store_first(const wchar_t* name); // True only the first time, for hints that are shown once.
int option_read(const wchar_t* name, int fallback); // Settings, kept in settings.ini beside the profiles.
bool option_write(const wchar_t* name, int value);
void inspect_folder(Profile&);
int search_score(const Profile&, const std::wstring& lowered_query);
const std::wstring& editor_name();
struct LaunchResult { int opened = 0, failed = 0; };
LaunchResult launch_profile(const Profile&, HWND owner);
std::wstring pick_folder(HWND owner);
// Places where Windows can start DevRelay. Each is off until the user turns it on, and only for this user.
enum class Link { Startup, FolderMenu, Command };
enum class LinkState { Off, On, Blocked }; // Blocked: turned off under Startup apps in Windows.
LinkState link_state(Link);
bool link_set(Link, bool on);
void links_refresh(); // Points them at this exe, in case it was moved or updated.
void git_start(HWND target, const Profile&, int revision);
void servers_start(HWND target);
void update_start(HWND target); // Asks GitHub for the latest release. Downloads nothing.

// ---- window.cpp, used by access.cpp ----
enum class Role { Button, Toggle, Edit, Row, Text };
struct Element {
    int id = 0;
    Role role = Role::Button;
    float x = 0, y = 0, w = 0, h = 0; // DIPs, relative to the client area.
    std::wstring name, value;
    bool on = false, enabled = true, focusable = true, offscreen = false;
};
const std::vector<Element>& ui_elements();
const Element* ui_find(int id);
int ui_focused();
void ui_set_focus(int id);
bool ui_set_text(int id, const std::wstring&);
RECT ui_screen_rect(const Element&);
RECT ui_screen_window();
int ui_hit_screen(double x, double y);

// ---- access.cpp ----
LRESULT access_get_object(HWND, WPARAM, LPARAM);
void access_focus_changed(HWND, int id);
void access_toggled(HWND, int id, bool on);
void access_layout_changed(HWND);
void access_announce(HWND, const std::wstring&);
void access_close(HWND);
