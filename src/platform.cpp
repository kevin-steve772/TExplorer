#include "i18n.h"
#include "platform.h"

#include <algorithm>
#include <cctype>
#include <clocale>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <sys/stat.h>

#include <curses.h>

extern "C" int PDC_wcwidth(const std::int32_t ucs);

#else

#include <cerrno>
#include <fcntl.h>
#include <ncurses.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

#endif

namespace fs = std::filesystem;

namespace {

#ifdef _WIN32

std::string wideToUtf8(const wchar_t* w) {
    if (!w)
        return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1)
        return "";
    std::string out((size_t)(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, &out[0], n, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty())
        return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0)
        return std::wstring();
    std::wstring out((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &out[0], n);
    return out;
}

std::wstring quoteWinArg(const std::wstring& a) {
    if (a.empty())
        return L"\"\"";
    if (a.find_first_of(L" \t\n\v\"") == std::wstring::npos)
        return a;
    std::wstring out = L"\"";
    size_t bs = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        if (a[i] == L'\\') {
            ++bs;
            continue;
        }
        if (a[i] == L'"') {
            out.append(bs * 2 + 1, L'\\');
            out.push_back(L'"');
        } else {
            out.append(bs, L'\\');
            out.push_back(a[i]);
        }
        bs = 0;
    }
    out.append(bs * 2, L'\\');
    out.push_back(L'"');
    return out;
}

fs::path knownFolder(REFKNOWNFOLDERID id) {
    PWSTR raw = nullptr;
    fs::path result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &raw)) && raw) {
        result = fs::path(raw);
        CoTaskMemFree(raw);
    }
    return result;
}

fs::path envPath(const wchar_t* name) {
    const wchar_t* v = _wgetenv(name);
    if (v && *v)
        return fs::path(v);
    return fs::path();
}

#else

fs::path envPath(const char* name) {
    const char* v = std::getenv(name);
    if (v && *v)
        return fs::path(v);
    return fs::path();
}

#endif

} // namespace

namespace plat {

void initConsole() {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
    static const char* locales[] = {".UTF-8", ".utf8", "C.UTF-8", ""};
    for (const char* loc : locales) {
        if (std::setlocale(LC_ALL, loc))
            break;
    }
#else
    std::setlocale(LC_ALL, "");
#endif
}

void enableMouseMotion() {
#ifndef _WIN32
    std::fputs("\033[?1002h\033[?1003h", stdout);
    std::fflush(stdout);
#endif
}

void disableMouseMotion() {
#ifndef _WIN32
    std::fputs("\033[?1003l\033[?1002l", stdout);
    std::fflush(stdout);
#endif
}

int charWidth(wchar_t wc) {
#if defined(PDCURSES)
    return PDC_wcwidth((std::int32_t)wc);
#else
    return wcwidth(wc);
#endif
}

std::string pathToUtf8(const fs::path& p) {
#if defined(__cpp_char8_t)
    auto s = p.u8string();
    return std::string(reinterpret_cast<const char*>(s.data()), s.size());
#else
    return p.u8string();
#endif
}

fs::path pathFromUtf8(const std::string& s) {
    return fs::u8path(s);
}

fs::path joinPath(const fs::path& dir, const std::string& utf8Name) {
    return dir / pathFromUtf8(utf8Name);
}

fs::path executablePath() {
#ifdef _WIN32
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, &buf[0], (DWORD)buf.size());
        if (n == 0)
            return fs::current_path();
        if (n < buf.size()) {
            buf.resize(n);
            return fs::path(buf);
        }
        buf.resize(buf.size() * 2);
    }
#elif defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    if (size > 0) {
        std::vector<char> buf(size);
        if (_NSGetExecutablePath(buf.data(), &size) == 0) {
            std::error_code ec;
            fs::path p = fs::weakly_canonical(fs::path(buf.data()), ec);
            return ec ? fs::path(buf.data()) : p;
        }
    }
    return fs::current_path();
#else
    std::error_code ec;
    fs::path p = fs::read_symlink("/proc/self/exe", ec);
    if (!ec && !p.empty()) {
        std::error_code cec;
        fs::path c = fs::weakly_canonical(p, cec);
        return cec ? p : c;
    }
    return fs::current_path();
#endif
}

fs::path executableDir() {
    return executablePath().parent_path();
}

fs::path stateDir() {
#ifdef _WIN32
    fs::path local = knownFolder(FOLDERID_LocalAppData);
    if (local.empty())
        local = envPath(L"LOCALAPPDATA");
    if (local.empty())
        local = homeDir() / L"AppData" / L"Local";
    return local / L"TExplorer";
#else
    return homeDir() / ".texplorer";
#endif
}

bool spawnDetached(const std::vector<std::string>& args) {
    if (args.empty())
        return false;
#ifdef _WIN32
    std::wstring exe = utf8ToWide(args[0]);
    std::wstring cmd;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i)
            cmd.push_back(L' ');
        cmd += quoteWinArg(utf8ToWide(args[i]));
    }
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ | GENERIC_WRITE,
                             FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING, 0, nullptr);
    if (nul != INVALID_HANDLE_VALUE) {
        si.dwFlags |= STARTF_USESTDHANDLES;
        si.hStdInput = nul;
        si.hStdOutput = nul;
        si.hStdError = nul;
    }
    PROCESS_INFORMATION pi{};
    DWORD flags = DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP;
    BOOL ok = CreateProcessW(exe.c_str(), &cmd[0], nullptr, nullptr,
                             nul != INVALID_HANDLE_VALUE, flags, nullptr,
                             nullptr, &si, &pi);
    if (nul != INVALID_HANDLE_VALUE)
        CloseHandle(nul);
    if (!ok)
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
#else
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (const std::string& a : args)
        argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    pid_t pid = fork();
    if (pid < 0)
        return false;
    if (pid == 0) {
        (void)setsid();
        pid_t pid2 = fork();
        if (pid2 < 0)
            _exit(127);
        if (pid2 > 0)
            _exit(0);
        int fd = open("/dev/null", O_RDWR);
        if (fd >= 0) {
            dup2(fd, STDIN_FILENO);
            dup2(fd, STDOUT_FILENO);
            dup2(fd, STDERR_FILENO);
            if (fd > STDERR_FILENO)
                close(fd);
        }
        execv(argv[0], argv.data());
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR)
            return false;
    }
    return WIFEXITED(status) && WEXITSTATUS(status) == 0;
#endif
}

bool localTime(std::time_t t, std::tm& out) {
    std::tm* tmp = std::localtime(&t);
    if (!tmp)
        return false;
    out = *tmp;
    return true;
}

int caseCmp(const char* a, const char* b) {
#ifdef _WIN32
    return _stricmp(a, b);
#else
    return strcasecmp(a, b);
#endif
}

FileMeta statFile(const fs::path& p) {
    FileMeta m;
#ifdef _WIN32
    struct _stat64 st {};
    if (_wstat64(p.c_str(), &st) != 0)
        return m;
    m.ok = true;
    m.size = (std::uintmax_t)st.st_size;
    m.mtime = (std::time_t)st.st_mtime;
    m.regular = ((st.st_mode & _S_IFMT) == _S_IFREG);
#else
    struct stat st {};
    if (::stat(p.c_str(), &st) != 0)
        return m;
    m.ok = true;
    m.size = (std::uintmax_t)st.st_size;
    m.mtime = st.st_mtime;
    m.regular = S_ISREG(st.st_mode);
#endif
    return m;
}

bool isExecutable(const fs::path& p) {
#ifdef _WIN32
    std::string ext = pathToUtf8(p.extension());
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
        return (char)std::tolower(c);
    });
    return ext == ".exe" || ext == ".com" || ext == ".bat" || ext == ".cmd" ||
           ext == ".ps1";
#else
    struct stat st {};
    if (::stat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
        return false;
    return ::access(p.c_str(), X_OK) == 0;
#endif
}

bool isHidden(const fs::path& p) {
    std::string name = pathToUtf8(p.filename());
    if (!name.empty() && name[0] == '.')
        return true;
#ifdef _WIN32
    DWORD attrs = GetFileAttributesW(p.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES &&
           (attrs & FILE_ATTRIBUTE_HIDDEN) != 0;
#else
    return false;
#endif
}

fs::path homeDir() {
#ifdef _WIN32
    fs::path p = knownFolder(FOLDERID_Profile);
    if (!p.empty())
        return p;
    p = envPath(L"USERPROFILE");
    if (!p.empty())
        return p;
    fs::path drive = envPath(L"HOMEDRIVE");
    fs::path hp = envPath(L"HOMEPATH");
    if (!drive.empty() && !hp.empty())
        return drive / hp;
    p = envPath(L"PUBLIC");
    if (!p.empty())
        return p;
    return fs::path(L"C:\\");
#else
    fs::path p = envPath("HOME");
    return p.empty() ? fs::path("/") : p;
#endif
}

std::vector<Location> userLocations() {
    std::vector<Location> out;
    fs::path home = homeDir();

#ifdef _WIN32
    struct Def {
        REFKNOWNFOLDERID id;
        const char* icon;
        i18n::Key label;
        const wchar_t* sub;
    };
    static const Def defs[] = {
        {FOLDERID_Profile, "~", i18n::Key::Home, nullptr},
        {FOLDERID_Desktop, "▣", i18n::Key::Desktop, L"Desktop"},
        {FOLDERID_Documents, "▤", i18n::Key::Documents, L"Documents"},
        {FOLDERID_Downloads, "↓", i18n::Key::Downloads, L"Downloads"},
        {FOLDERID_Pictures, "▦", i18n::Key::Pictures, L"Pictures"},
        {FOLDERID_Music, "♪", i18n::Key::Music, L"Music"},
        {FOLDERID_Videos, "▷", i18n::Key::Videos, L"Videos"},
    };
    for (const auto& d : defs) {
        fs::path p = knownFolder(d.id);
        std::error_code ec;
        if (p.empty() || !fs::is_directory(p, ec)) {
            ec.clear();
            p = d.sub ? (home / d.sub) : home;
        }
        if (!p.empty() && fs::is_directory(p, ec))
            out.push_back({d.icon, i18n::tr(d.label), p});
    }
#else
    struct Def {
        const char* icon;
        i18n::Key label;
        const char* sub;
    };
    static const Def defs[] = {
        {"~", i18n::Key::Home, nullptr},
        {"▣", i18n::Key::Desktop, "Desktop"},
        {"▤", i18n::Key::Documents, "Documents"},
        {"↓", i18n::Key::Downloads, "Downloads"},
        {"▦", i18n::Key::Pictures, "Pictures"},
        {"♪", i18n::Key::Music, "Music"},
        {"▷", i18n::Key::Videos, "Videos"},
    };
    for (const auto& d : defs) {
        fs::path p = d.sub ? (home / d.sub) : home;
        std::error_code ec;
        if (fs::is_directory(p, ec))
            out.push_back({d.icon, i18n::tr(d.label), p});
    }
#endif
    return out;
}

std::vector<Location> rootLocations() {
    std::vector<Location> out;
#ifdef _WIN32
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i)))
            continue;
        char letter = (char)('A' + i);
        std::string label;
        label += letter;
        label += ":\\";
        fs::path root = fs::path(label);
        std::error_code ec;
        if (fs::is_directory(root, ec))
            out.push_back({"▣", label, root});
    }
    if (out.empty())
        out.push_back({"▣", "C:\\", fs::path(L"C:\\")});
#else
    out.push_back({"/", i18n::tr(i18n::Key::Root), fs::path("/")});
#endif
    return out;
}

fs::path trashBaseDir() {
#ifdef _WIN32
    fs::path local = knownFolder(FOLDERID_LocalAppData);
    if (local.empty())
        local = envPath(L"LOCALAPPDATA");
    if (local.empty())
        local = homeDir() / L"AppData" / L"Local";
    return local / L"TExplorer" / L"Trash";
#else
    fs::path xdg = envPath("XDG_DATA_HOME");
    if (!xdg.empty())
        return xdg / "Trash";
    fs::path home = envPath("HOME");
    if (!home.empty())
        return home / ".local" / "share" / "Trash";
    return fs::path(".local") / "share" / "Trash";
#endif
}

std::string rootLabel(const fs::path& p) {
#ifdef _WIN32
    fs::path r = p.root_path();
    return pathToUtf8(r.empty() ? p : r);
#else
    (void)p;
    return "/";
#endif
}

bool validFileName(const std::string& name) {
    if (name.empty() || name == "." || name == "..")
        return false;
#ifdef _WIN32
    static const std::string invalid = "<>:\"/\\|?*";
    for (unsigned char c : name) {
        if (c < 32)
            return false;
        if (invalid.find((char)c) != std::string::npos)
            return false;
    }
    char last = name.back();
    if (last == ' ' || last == '.')
        return false;

    std::string base = name.substr(0, name.find('.'));
    std::string lower;
    lower.reserve(base.size());
    for (char c : base)
        lower.push_back((char)std::tolower((unsigned char)c));
    static const char* reserved[] = {
        "con",  "prn",  "aux",  "nul",  "com1", "com2", "com3", "com4",
        "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3",
        "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    for (const char* r : reserved) {
        if (lower == r)
            return false;
    }
    return true;
#else
    return name.find('/') == std::string::npos &&
           name.find('\0') == std::string::npos;
#endif
}

std::vector<std::string> commandLineArgs(int argc, char** argv) {
    std::vector<std::string> out;
#ifdef _WIN32
    int wargc = 0;
    LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
    if (wargv) {
        for (int i = 0; i < wargc; ++i)
            out.push_back(wideToUtf8(wargv[i]));
        LocalFree(wargv);
    }
    if (out.empty()) {
        for (int i = 0; i < argc; ++i)
            out.push_back(argv[i] ? argv[i] : "");
    }
#else
    for (int i = 0; i < argc; ++i)
        out.push_back(argv[i] ? argv[i] : "");
#endif
    return out;
}

bool openNeedsSuspend() {
#ifdef _WIN32
    return false;
#else
    return true;
#endif
}

OpenOutcome openExternal(const fs::path& p, const fs::path& cwd,
                         bool executable) {
    OpenOutcome o;
#ifdef _WIN32
    std::wstring file = p.wstring();
    std::wstring dir = cwd.wstring();
    HINSTANCE r = ShellExecuteW(nullptr, L"open", file.c_str(), nullptr,
                                dir.c_str(), SW_SHOWNORMAL);
    std::intptr_t code = (std::intptr_t)r;
    if (code > 32) {
        o.ok = true;
        o.message = i18n::tf(executable ? i18n::Key::RunDone
                                        : i18n::Key::OpenDone,
                             pathToUtf8(p.filename()).c_str());
    } else {
        o.ok = false;
        o.message = i18n::tf(i18n::Key::CannotOpen,
                             pathToUtf8(p.filename()).c_str());
    }
#else
    pid_t pid = fork();
    if (pid == 0) {
        (void)chdir(cwd.c_str());
        if (executable)
            execl(p.c_str(), p.filename().c_str(), (char*)nullptr);
        else
            execlp("nano", "nano", p.c_str(), (char*)nullptr);
        _exit(127);
    }

    int status = 0;
    if (pid > 0)
        waitpid(pid, &status, 0);

    if (pid < 0) {
        o.ok = false;
        o.message = i18n::tr(i18n::Key::ProcessStartFailed);
    } else if (WIFEXITED(status) && WEXITSTATUS(status) == 127) {
        o.ok = false;
        o.message = executable
                        ? i18n::tf(i18n::Key::RunFailed,
                                   pathToUtf8(p.filename()).c_str())
                        : i18n::tr(i18n::Key::NanoStartFailed);
    } else {
        o.ok = true;
        o.message = executable
                        ? i18n::tf(i18n::Key::RunDone,
                                   pathToUtf8(p.filename()).c_str())
                        : i18n::tf(i18n::Key::NanoEdited,
                                   pathToUtf8(p.filename()).c_str());
    }
#endif
    return o;
}

} // namespace plat
