// Storage, app launching, git and port queries. No UI in here.
#include "relay.h"
#include <winhttp.h>
#include <iphlpapi.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <stdio.h>
#include <memory>

#pragma comment(linker, "/NODEFAULTLIB:msvcprt")
#pragma comment(linker, "/NODEFAULTLIB:libucrt")
#pragma comment(lib, "libcmt")
#pragma comment(lib, "libcpmt")
#pragma comment(lib, "libvcruntime")
#pragma comment(lib, "ucrt")

static const size_t kMaxProfileBytes = 32768;
static const size_t kMaxProfiles = 500;
static std::wstring home;
static int next_uid = 1;

static const uint8_t* bytes(const std::string& s) { return reinterpret_cast<const uint8_t*>(s.data()); }

std::string utf8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}
std::wstring wide(const char* s, int length) {
    if (length < 0) length = (int)strlen(s);
    if (!length) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s, length, nullptr, 0);
    std::wstring out(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s, length, out.data(), n);
    return out;
}
std::wstring lower(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(s.data(), (DWORD)s.size());
    return s;
}
static std::wstring env(const wchar_t* name) {
    DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (!n) return {};
    std::wstring out(n, 0);
    out.resize(GetEnvironmentVariableW(name, out.data(), n));
    return out;
}
static bool is_file(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}
static bool is_folder(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
// Only drive paths: a network path could block the window or leak credentials.
bool local_folder(const std::wstring& p) {
    if (p.size() < 3 || !iswalpha(p[0]) || p[1] != L':' || (p[2] != L'\\' && p[2] != L'/')) return false;
    if (p.find_first_of(L"\"\r\n\t<>|?*") != std::wstring::npos) return false;
    return is_folder(p);
}
std::wstring tidy_folder(const std::wstring& p) {
    wchar_t full[2048];
    DWORD n = GetFullPathNameW(p.c_str(), ARRAYSIZE(full), full, nullptr);
    std::wstring out = n && n < ARRAYSIZE(full) ? full : p;
    while (out.size() > 3 && out.back() == L'\\') out.pop_back();
    return out;
}

// ---- Profiles: one JSON file each, encoded and checked in Blood ----

bool store_open() {
    home = env(L"DEVRELAY_HOME");
    if (home.empty()) {
        home = env(L"LOCALAPPDATA");
        if (home.empty()) return false;
        home += L"\\DevRelay";
    }
    if (!CreateDirectoryW(home.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    return local_folder(home);
}
static bool read_file(const std::wstring& path, std::string& out) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    DWORD got = 0;
    bool ok = GetFileSizeEx(h, &size) && size.QuadPart > 0 && size.QuadPart < (LONGLONG)kMaxProfileBytes;
    if (ok) {
        out.resize((size_t)size.QuadPart);
        ok = ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size();
    }
    CloseHandle(h);
    return ok;
}
// Writes beside the target and renames, so a crash never leaves half a profile.
static bool write_file(const std::wstring& path, const std::string& data) {
    std::wstring temp = path + L".tmp";
    HANDLE h = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(h, data.data(), (DWORD)data.size(), &wrote, nullptr) && wrote == data.size() && FlushFileBuffers(h);
    CloseHandle(h);
    if (ok) ok = MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) DeleteFileW(temp.c_str());
    return ok;
}
static bool encode(const Profile& p, std::string& out) {
    std::string n = utf8(p.name), r = utf8(p.root), c = utf8(p.command);
    out.assign(kMaxProfileBytes, 0);
    int len = relay_profile_encode(bytes(n), n.size(), bytes(r), r.size(), bytes(c), c.size(), p.mask, (uint8_t*)out.data(), out.size());
    if (len <= 0) return false;
    out.resize(len);
    return true;
}
static bool decode(const std::string& raw, Profile& p) {
    std::string field(kMaxProfileBytes, 0);
    std::wstring* parts[] = {&p.name, &p.root, &p.command};
    for (uint32_t i = 0; i < 3; i++) {
        int n = relay_profile_field(bytes(raw), raw.size(), i, (uint8_t*)field.data(), field.size());
        if (n < 0) return false;
        *parts[i] = wide(field.data(), n);
    }
    int mask = relay_profile_actions(bytes(raw), raw.size());
    if (mask < 1 || mask > 7) return false;
    p.mask = (unsigned)mask;
    return true;
}
// Most recently used first: launching a project touches its file.
std::vector<Profile> store_load() {
    struct Dated { Profile p; ULONGLONG when; };
    std::vector<Dated> found;
    WIN32_FIND_DATAW f;
    HANDLE h = FindFirstFileW((home + L"\\*.json").c_str(), &f);
    if (h == INVALID_HANDLE_VALUE) return {};
    do {
        if (f.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        Dated d;
        std::string raw;
        d.p.file = home + L"\\" + f.cFileName;
        if (!read_file(d.p.file, raw) || !decode(raw, d.p)) continue;
        d.p.uid = next_uid++;
        d.when = ((ULONGLONG)f.ftLastWriteTime.dwHighDateTime << 32) | f.ftLastWriteTime.dwLowDateTime;
        inspect_folder(d.p);
        found.push_back(std::move(d));
    } while (found.size() < kMaxProfiles && FindNextFileW(h, &f));
    FindClose(h);
    std::stable_sort(found.begin(), found.end(), [](const Dated& a, const Dated& b) { return a.when > b.when; });
    std::vector<Profile> out;
    for (Dated& d : found) out.push_back(std::move(d.p));
    return out;
}
bool store_save(Profile& p) {
    std::string json;
    if (!encode(p, json)) return false;
    if (p.file.empty()) {
        GUID g;
        wchar_t id[40];
        if (FAILED(CoCreateGuid(&g)) || !StringFromGUID2(g, id, ARRAYSIZE(id))) return false;
        p.file = home + L"\\" + id + L".json";
    }
    if (!p.uid) p.uid = next_uid++;
    return write_file(p.file, json);
}
bool store_remove(const Profile& p) { return DeleteFileW(p.file.c_str()) != 0; }
bool store_first(const wchar_t* name) {
    HANDLE f = CreateFileW((home + L"\\" + name).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    CloseHandle(f);
    return true;
}
int option_read(const wchar_t* name, int fallback) {
    return (int)GetPrivateProfileIntW(L"DevRelay", name, fallback, (home + L"\\settings.ini").c_str());
}
bool option_write(const wchar_t* name, int value) {
    return WritePrivateProfileStringW(L"DevRelay", name, std::to_wstring(value).c_str(), (home + L"\\settings.ini").c_str());
}
void store_touch(const Profile& p) {
    HANDLE h = CreateFileW(p.file.c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    SetFileTime(h, nullptr, nullptr, &now);
    CloseHandle(h);
}
void inspect_folder(Profile& p) {
    // In the order that relay_project_stack names them.
    static const wchar_t* markers[][3] = {
        {L"package.blood", L"workspace.blood"}, {L"Cargo.toml"}, {L"go.mod"}, {L"tsconfig.json"}, {L"package.json"},
        {L"pyproject.toml", L"requirements.txt", L"manage.py"}, {L"global.json", L"Directory.Build.props"},
        {L"pom.xml", L"build.gradle", L"build.gradle.kts"}, {L"composer.json"}, {L"Gemfile"},
        {L"CMakeLists.txt", L"Makefile"}, {L"docker-compose.yml", L"compose.yaml", L"Dockerfile"}};
    p.stack.clear();
    p.exists = local_folder(p.root);
    if (!p.exists) return;
    uint32_t mask = 0;
    for (size_t i = 0; i < ARRAYSIZE(markers); i++)
        for (const wchar_t* m : markers[i])
            if (m && is_file(p.root + L"\\" + m)) mask |= 1u << i;
    for (const wchar_t* pattern : {L"\\*.sln", L"\\*.slnx", L"\\*.csproj"}) {
        WIN32_FIND_DATAW f;
        HANDLE h = FindFirstFileW((p.root + pattern).c_str(), &f);
        if (h != INVALID_HANDLE_VALUE) { mask |= 1u << 6; FindClose(h); }
    }
    char name[32];
    int n = relay_project_stack(mask, (uint8_t*)name, sizeof(name));
    if (n > 0) p.stack = wide(name, n);
}
int search_score(const Profile& p, const std::wstring& query) {
    std::string n = utf8(lower(p.name)), r = utf8(lower(p.root)), q = utf8(query);
    return relay_search_score(bytes(n), n.size(), bytes(r), r.size(), bytes(q), q.size());
}

// ---- Launching ----

struct Editor { std::wstring name, exe; };
static const Editor& editor() {
    static const Editor found = [] {
        struct Known { const wchar_t *name, *base, *path; } known[] = {
            {L"VS Code", L"LOCALAPPDATA", L"\\Programs\\Microsoft VS Code\\Code.exe"},
            {L"VS Code", L"ProgramFiles", L"\\Microsoft VS Code\\Code.exe"},
            {L"Cursor", L"LOCALAPPDATA", L"\\Programs\\cursor\\Cursor.exe"},
            {L"Windsurf", L"LOCALAPPDATA", L"\\Programs\\Windsurf\\Windsurf.exe"},
            {L"VSCodium", L"LOCALAPPDATA", L"\\Programs\\VSCodium\\VSCodium.exe"},
            {L"VSCodium", L"ProgramFiles", L"\\VSCodium\\VSCodium.exe"},
            {L"VS Code Insiders", L"LOCALAPPDATA", L"\\Programs\\Microsoft VS Code Insiders\\Code - Insiders.exe"},
            {L"Zed", L"LOCALAPPDATA", L"\\Programs\\Zed\\Zed.exe"}};
        for (const Known& k : known) {
            std::wstring base = env(k.base);
            if (!base.empty() && is_file(base + k.path)) return Editor{k.name, base + k.path};
        }
        return Editor{L"VS Code", L""};
    }();
    return found;
}
const std::wstring& editor_name() { return editor().name; }

static bool open_app(const std::wstring& file, const std::wstring& args, const std::wstring& dir, HWND owner) {
    SHELLEXECUTEINFOW s = {sizeof(s)};
    s.fMask = SEE_MASK_FLAG_NO_UI;
    s.hwnd = owner;
    s.lpVerb = L"open";
    s.lpFile = file.c_str();
    s.lpParameters = args.empty() ? nullptr : args.c_str();
    s.lpDirectory = dir.c_str();
    s.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&s);
}
// The start command travels in an environment variable, so it needs no quoting.
// A new console opens in the user's default terminal app (Windows Terminal on Windows 11).
static bool open_terminal(const Profile& p) {
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, ARRAYSIZE(sys));
    std::wstring exe = std::wstring(sys) + L"\\WindowsPowerShell\\v1.0\\powershell.exe";
    std::wstring line = L"\"" + exe + L"\" -NoLogo";
    size_t from = p.command.find_first_not_of(L' ');
    bool run = from != std::wstring::npos;
    if (run) line += L" -NoExit -Command \"Invoke-Expression $env:DEVRELAY_COMMAND\"";
    SetEnvironmentVariableW(L"DEVRELAY_COMMAND", run ? p.command.c_str() : nullptr);
    STARTUPINFOW si = {sizeof(si)};
    PROCESS_INFORMATION pi = {};
    bool ok = CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE, nullptr, p.root.c_str(), &si, &pi);
    SetEnvironmentVariableW(L"DEVRELAY_COMMAND", nullptr);
    if (ok) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
    return ok;
}
LaunchResult launch_profile(const Profile& p, HWND owner) {
    LaunchResult r;
    if (!local_folder(p.root)) return r;
    auto count = [&](bool ok) { ok ? r.opened++ : r.failed++; };
    std::wstring quoted = L"\"" + p.root + (p.root.back() == L'\\' ? L".\"" : L"\"");
    if (p.mask & OPEN_EXPLORER) count(open_app(p.root, L"", p.root, owner));
    if (p.mask & OPEN_TERMINAL) count(open_terminal(p));
    if (p.mask & OPEN_EDITOR) count(!editor().exe.empty() && open_app(editor().exe, quoted, p.root, owner));
    return r;
}
std::wstring pick_folder(HWND owner) {
    std::wstring out;
    IFileOpenDialog* dialog = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog)))) return out;
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dialog->SetTitle(L"Choose a project folder");
    IShellItem* item = nullptr;
    if (SUCCEEDED(dialog->Show(owner)) && SUCCEEDED(dialog->GetResult(&item))) {
        PWSTR path = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) { out = path; CoTaskMemFree(path); }
        item->Release();
    }
    dialog->Release();
    return out;
}

// ---- Starting DevRelay from Windows ----

static const wchar_t* RUN_KEY = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* RUN_APPROVED = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
static const wchar_t* MENU_KEYS[] = {L"Software\\Classes\\Directory\\shell\\DevRelay", L"Software\\Classes\\Directory\\Background\\shell\\DevRelay"};

static std::wstring own_exe() {
    wchar_t b[2048];
    DWORD n = GetModuleFileNameW(nullptr, b, ARRAYSIZE(b));
    return n && n < ARRAYSIZE(b) ? std::wstring(b, n) : std::wstring();
}
static std::wstring reg_text(const std::wstring& key, const wchar_t* name) {
    wchar_t b[4096];
    DWORD n = sizeof(b);
    return RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, b, &n) == ERROR_SUCCESS ? b : L"";
}
static bool reg_write(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(), (DWORD)((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
static std::wstring startup_line() { return L"\"" + own_exe() + L"\" --background"; }
// "\." keeps the closing quote apart from the backslash of a drive root.
static std::wstring menu_line(int i) { return L"\"" + own_exe() + (i ? L"\" \"%V\\.\"" : L"\" \"%1\\.\""); }

// A small command file in the folder that Windows already has on PATH for this.
static std::wstring command_file() { return env(L"LOCALAPPDATA") + L"\\Microsoft\\WindowsApps\\devrelay.cmd"; }
static const char* COMMAND_MARK = "rem Made by DevRelay";
static bool plain(const std::wstring& s) { return std::all_of(s.begin(), s.end(), [](wchar_t c) { return c < 128; }); }
static std::string command_text() {
    std::wstring exe = own_exe(), user = env(L"USERPROFILE"), prefix;
    if (exe.empty()) return {};
    // Command files are read in an old code page, so names with accents must not appear in them.
    if (!plain(exe) && !user.empty() && lower(exe).rfind(lower(user) + L"\\", 0) == 0) { prefix = L"%USERPROFILE%"; exe.erase(0, user.size()); }
    if (!plain(exe)) {
        wchar_t b[2048];
        DWORD n = GetShortPathNameW(own_exe().c_str(), b, ARRAYSIZE(b));
        prefix.clear();
        exe = n && n < ARRAYSIZE(b) ? b : L"";
        if (exe.empty() || !plain(exe)) return {};
    }
    std::wstring safe;
    for (wchar_t c : exe) { safe += c; if (c == L'%') safe += c; }
    std::string q = "\"" + utf8(prefix + safe) + "\" %*\r\n";
    return "@echo off\r\n" + std::string(COMMAND_MARK) + ". Turn it off in DevRelay's settings.\r\n"
           "if \"%~1\"==\"--help\" goto wait\r\nif \"%~1\"==\"plan\" goto wait\r\nstart \"\" " + q + "exit /b\r\n:wait\r\n" + q;
}
LinkState link_state(Link k) {
    if (k == Link::Startup) {
        if (reg_text(RUN_KEY, L"DevRelay").empty()) return LinkState::Off;
        BYTE b[64] = {};
        DWORD n = sizeof(b);
        bool set = RegGetValueW(HKEY_CURRENT_USER, RUN_APPROVED, L"DevRelay", RRF_RT_REG_BINARY, nullptr, b, &n) == ERROR_SUCCESS;
        return set && n && b[0] & 1 ? LinkState::Blocked : LinkState::On;
    }
    if (k == Link::FolderMenu) return reg_text(std::wstring(MENU_KEYS[0]) + L"\\command", nullptr).empty() ? LinkState::Off : LinkState::On;
    std::string have;
    return read_file(command_file(), have) && have.find(COMMAND_MARK) != std::string::npos ? LinkState::On : LinkState::Off;
}
bool link_set(Link k, bool on) {
    if (k == Link::Startup) {
        if (on) return !own_exe().empty() && reg_write(RUN_KEY, L"DevRelay", startup_line());
        LSTATUS e = RegDeleteKeyValueW(HKEY_CURRENT_USER, RUN_KEY, L"DevRelay");
        return e == ERROR_SUCCESS || e == ERROR_FILE_NOT_FOUND;
    }
    if (k == Link::FolderMenu) {
        bool ok = !on || !own_exe().empty();
        for (int i = 0; i < 2 && ok; i++) {
            std::wstring key = MENU_KEYS[i];
            if (on) ok = reg_write(key, nullptr, L"Open in DevRelay") && reg_write(key, L"Icon", own_exe()) && reg_write(key + L"\\command", nullptr, menu_line(i));
            else { LSTATUS e = RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str()); ok = e == ERROR_SUCCESS || e == ERROR_FILE_NOT_FOUND; }
        }
        SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
        return ok;
    }
    std::wstring file = command_file();
    bool ours = link_state(k) == LinkState::On;
    if (!on) return !ours || DeleteFileW(file.c_str());
    if (is_file(file) && !ours) return false; // Someone else's command.
    std::string text = command_text();
    return !text.empty() && lower(env(L"PATH")).find(L"\\microsoft\\windowsapps") != std::wstring::npos && write_file(file, text);
}
void links_refresh() {
    std::string have;
    if (link_state(Link::Startup) != LinkState::Off && reg_text(RUN_KEY, L"DevRelay") != startup_line()) link_set(Link::Startup, true);
    if (link_state(Link::FolderMenu) == LinkState::On && reg_text(std::wstring(MENU_KEYS[0]) + L"\\command", nullptr) != menu_line(0)) link_set(Link::FolderMenu, true);
    if (link_state(Link::Command) == LinkState::On && read_file(command_file(), have) && have != command_text()) link_set(Link::Command, true);
}

// ---- Git ----

static std::wstring git_exe() {
    for (const wchar_t* base : {L"ProgramFiles", L"LOCALAPPDATA"}) {
        std::wstring p = env(base) + (base[0] == L'L' ? L"\\Programs" : L"") + L"\\Git\\cmd\\git.exe";
        if (is_file(p)) return p;
    }
    // Look only in PATH folders, never in the project folder.
    std::wstring path = env(L"PATH");
    for (size_t at = 0; at < path.size();) {
        size_t end = std::min(path.find(L';', at), path.size());
        std::wstring dir = path.substr(at, end - at);
        if (dir.size() > 2 && dir[1] == L':' && is_file(dir + L"\\git.exe")) return dir + L"\\git.exe";
        at = end + 1;
    }
    return {};
}
static bool git_capture(const std::wstring& dir, std::string& out) {
    static const std::wstring git = git_exe();
    if (git.empty()) return false;
    SECURITY_ATTRIBUTES sa = {sizeof(sa), nullptr, TRUE};
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);
    STARTUPINFOW si = {sizeof(si)};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = wr;
    si.hStdError = nul;
    PROCESS_INFORMATION pi = {};
    // fsmonitor can run a program named by the repository, so it is switched off.
    std::wstring line = L"\"" + git + L"\" --no-optional-locks -c core.fsmonitor=false status --porcelain=v1 --branch";
    bool ok = CreateProcessW(git.c_str(), line.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, dir.c_str(), &si, &pi);
    CloseHandle(wr);
    CloseHandle(nul);
    if (!ok) { CloseHandle(rd); return false; }
    ULONGLONG deadline = GetTickCount64() + 8000;
    bool late = false;
    for (;;) {
        DWORD ready = 0, got = 0;
        if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &ready, nullptr)) break;
        if (ready) {
            char part[4096];
            if (!ReadFile(rd, part, std::min<DWORD>(ready, sizeof(part)), &got, nullptr)) break;
            if (out.size() < (4u << 20)) out.append(part, got);
        } else {
            Sleep(5);
        }
        if (GetTickCount64() > deadline) { late = true; TerminateProcess(pi.hProcess, 1); break; }
    }
    DWORD code = 1;
    WaitForSingleObject(pi.hProcess, 500);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(rd);
    return !late && code == 0;
}
struct GitTask { HWND target; GitResult* result; };
static DWORD WINAPI git_worker(void* arg) {
    std::unique_ptr<GitTask> t((GitTask*)arg);
    std::string raw;
    if (git_capture(t->result->root, raw)) {
        char branch[512];
        t->result->changed = relay_git_summary(bytes(raw), raw.size(), (uint8_t*)branch, sizeof(branch), &t->result->ahead, &t->result->behind);
        if (t->result->changed >= 0) t->result->branch = wide(branch);
    }
    if (!PostMessageW(t->target, WM_RELAY_GIT, 0, (LPARAM)t->result)) delete t->result;
    return 0;
}
void git_start(HWND target, const Profile& p, int revision) {
    GitResult* r = new GitResult;
    r->uid = p.uid;
    r->revision = revision;
    r->root = p.root;
    GitTask* t = new GitTask{target, r};
    HANDLE h = CreateThread(nullptr, 0, git_worker, t, 0, nullptr);
    if (h) { CloseHandle(h); return; }
    delete t;
    if (!PostMessageW(target, WM_RELAY_GIT, 0, (LPARAM)r)) delete r;
}

// ---- Local servers ----

static void add_server(std::vector<Server>& out, unsigned port, DWORD pid) {
    for (const Server& s : out) if (s.port == port) return;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return;
    wchar_t path[1024];
    DWORD n = ARRAYSIZE(path);
    bool ok = QueryFullProcessImageNameW(h, 0, path, &n);
    CloseHandle(h);
    if (!ok) return;
    const wchar_t* base = wcsrchr(path, L'\\');
    std::wstring name = lower(base ? base + 1 : path);
    std::string narrow = utf8(name);
    int kind = relay_server_kind(bytes(narrow), narrow.size(), port);
    if (!kind) return;
    Server s;
    s.port = port;
    s.pid = pid;
    s.web = kind == 1;
    s.process = name.substr(0, name.rfind(L'.'));
    out.push_back(s);
}
template <class Table, class Each> static void each_listener(ULONG family, Each each) {
    DWORD size = 0;
    std::vector<char> buffer;
    for (int tries = 0; tries < 4; tries++) {
        DWORD e = GetExtendedTcpTable(buffer.empty() ? nullptr : buffer.data(), &size, FALSE, family, TCP_TABLE_OWNER_PID_LISTENER, 0);
        if (e == NO_ERROR && !buffer.empty()) {
            const Table* t = (const Table*)buffer.data();
            for (DWORD i = 0; i < t->dwNumEntries; i++) each(ntohs((u_short)t->table[i].dwLocalPort), t->table[i].dwOwningPid);
            return;
        }
        if (e != ERROR_INSUFFICIENT_BUFFER) return;
        buffer.resize(size + 1024);
        size = (DWORD)buffer.size();
    }
}
static DWORD WINAPI servers_worker(void* arg) {
    auto* out = new std::vector<Server>;
    auto add = [&](unsigned port, DWORD pid) { add_server(*out, port, pid); };
    each_listener<MIB_TCPTABLE_OWNER_PID>(AF_INET, add);
    each_listener<MIB_TCP6TABLE_OWNER_PID>(AF_INET6, add);
    std::sort(out->begin(), out->end(), [](const Server& a, const Server& b) { return a.web != b.web ? a.web : a.port < b.port; });
    if (!PostMessageW((HWND)arg, WM_RELAY_SERVERS, 0, (LPARAM)out)) delete out;
    return 0;
}
void servers_start(HWND target) {
    HANDLE h = CreateThread(nullptr, 0, servers_worker, target, 0, nullptr);
    if (h) CloseHandle(h);
    else PostMessageW(target, WM_RELAY_SERVERS, 0, (LPARAM) new std::vector<Server>);
}

// ---- Updates ----

// The "latest" address redirects to the newest release, whose address ends in its version.
static DWORD WINAPI update_worker(void* arg) {
    std::wstring url = env(L"DEVRELAY_UPDATE_URL"), found; // Set only by tests.
    if (url.empty()) url = DEVRELAY_RELEASES;
    bool answered = false;
    wchar_t host[256] = L"", path[1024] = L"", address[2048] = L"";
    URL_COMPONENTS u = {sizeof(u)};
    u.lpszHostName = host; u.dwHostNameLength = ARRAYSIZE(host);
    u.lpszUrlPath = path; u.dwUrlPathLength = ARRAYSIZE(path);
    if (WinHttpCrackUrl(url.c_str(), 0, 0, &u)) {
        HINTERNET s = WinHttpOpen(L"DevRelay", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
        HINTERNET c = s ? WinHttpConnect(s, host, u.nPort, 0) : nullptr;
        HINTERNET r = c ? WinHttpOpenRequest(c, L"HEAD", path, nullptr, nullptr, nullptr, u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
        DWORD off = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES, n = sizeof(address);
        if (r && WinHttpSetTimeouts(r, 8000, 8000, 8000, 8000) && WinHttpSetOption(r, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof(off)) &&
            WinHttpSendRequest(r, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(r, nullptr) &&
            WinHttpQueryHeaders(r, WINHTTP_QUERY_LOCATION, nullptr, address, &n, nullptr)) {
            answered = true;
            std::string a = utf8(address), now = DEVRELAY_VERSION;
            int at = relay_update_newer(bytes(a), a.size(), bytes(now), now.size());
            if (at > 0) found = wide(a.c_str() + at);
        }
        for (HINTERNET h : {r, c, s}) if (h) WinHttpCloseHandle(h);
    }
    auto* answer = new std::wstring(found);
    if (!PostMessageW((HWND)arg, WM_RELAY_UPDATE, answered, (LPARAM)answer)) delete answer;
    return 0;
}
void update_start(HWND target) {
    HANDLE h = CreateThread(nullptr, 0, update_worker, target, 0, nullptr);
    if (h) CloseHandle(h);
    else PostMessageW(target, WM_RELAY_UPDATE, 0, (LPARAM)new std::wstring());
}

// ---- Command line ----

extern "C" int32_t relay_win_attach_console(void) {
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out && out != INVALID_HANDLE_VALUE && GetFileType(out) != FILE_TYPE_UNKNOWN) return 0;
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) return 1;
    HANDLE con = CreateFileW(L"CONOUT$", GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    SetStdHandle(STD_OUTPUT_HANDLE, con);
    SetStdHandle(STD_ERROR_HANDLE, con);
    FILE* f = nullptr;
    freopen_s(&f, "CONOUT$", "w", stdout);
    return 0;
}

// Round trip through Blood and the disk. Refuses to touch the real profile folder.
extern "C" int32_t relay_win_self_test(void) {
    if (env(L"DEVRELAY_HOME").empty()) return 1;
    if (!store_open()) return 2;
    size_t before = store_load().size();
    Profile p;
    p.name = L"Relay Tëst 測試";
    p.root = tidy_folder(home + L"\\");
    p.command = L"echo \"a; b\" | more && dir";
    p.mask = 7;
    if (!store_save(p)) return 3;
    std::vector<Profile> all = store_load();
    if (all.size() != before + 1) return 4;
    auto it = std::find_if(all.begin(), all.end(), [&](const Profile& q) { return q.file == p.file; });
    if (it == all.end() || it->name != p.name || it->root != p.root || it->command != p.command || it->mask != 7 || !it->exists) return 5;
    if (search_score(p, L"tëst") <= 0 || search_score(p, L"zzz") >= 0) return 6;
    if (!store_remove(p) || store_load().size() != before) return 7;
    p.name = L"  ";
    p.file.clear();
    if (store_save(p)) return 8;
    if (local_folder(L"\\\\server\\share") || local_folder(L"C:\\no\\such\\folder")) return 9;
    return 0;
}
