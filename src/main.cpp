#ifdef _WIN32
#include <curses.h>
#else
#include <ncurses.h>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <iterator>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <vector>

#include "i18n.h"
#include "platform.h"

namespace fs = std::filesystem;

#ifdef _WIN32
static const char* ICON_DIR = "▣";
static const char* ICON_FILE = "▤";
static const char* ICON_LINK = "↗";
static const char* ICON_TRASH = "♻";
#else
static const char* ICON_DIR = "📁";
static const char* ICON_FILE = "📄";
static const char* ICON_LINK = "🔗";
static const char* ICON_TRASH = "🗑";
#endif

static fs::path configFilePath() {
    return plat::executableDir() / "config.json";
}

static fs::path stateRootDir() {
    return plat::stateDir();
}

static fs::path tasksDirPath() {
    return stateRootDir() / "tasks";
}

static fs::path sessionsDirPath() {
    return stateRootDir() / "sessions";
}

enum class Theme { Dark, Light, Classic };

struct AppSettings {
    i18n::Lang lang = i18n::Lang::SimplifiedChinese;
    Theme theme = Theme::Dark;
    bool highContrast = false;
    bool animations = true;
    bool hasLanguage = false;
};

static bool configStringValue(const std::string& text, const std::string& key,
                              std::string& out) {
    std::string needle = "\"" + key + "\"";
    std::size_t pos = text.find(needle);
    if (pos == std::string::npos)
        return false;
    std::size_t colon = text.find(':', pos + needle.size());
    if (colon == std::string::npos)
        return false;
    std::size_t q1 = text.find('"', colon + 1);
    if (q1 == std::string::npos)
        return false;
    std::size_t q2 = text.find('"', q1 + 1);
    if (q2 == std::string::npos)
        return false;
    out = text.substr(q1 + 1, q2 - q1 - 1);
    return true;
}

static bool configBoolValue(const std::string& text, const std::string& key,
                            bool& out) {
    std::string needle = "\"" + key + "\"";
    std::size_t pos = text.find(needle);
    if (pos == std::string::npos)
        return false;
    std::size_t colon = text.find(':', pos + needle.size());
    if (colon == std::string::npos)
        return false;
    std::size_t t = text.find("true", colon + 1);
    std::size_t f = text.find("false", colon + 1);
    if (t == std::string::npos && f == std::string::npos)
        return false;
    if (t != std::string::npos && (f == std::string::npos || t < f)) {
        out = true;
        return true;
    }
    out = false;
    return true;
}

static bool parseThemeCode(const std::string& value, Theme& out) {
    if (value == "dark")
        out = Theme::Dark;
    else if (value == "light")
        out = Theme::Light;
    else if (value == "classic")
        out = Theme::Classic;
    else
        return false;
    return true;
}

static const char* themeCode(Theme theme) {
    switch (theme) {
    case Theme::Light:
        return "light";
    case Theme::Classic:
        return "classic";
    case Theme::Dark:
    default:
        return "dark";
    }
}

static bool readConfig(const fs::path& path, AppSettings& out) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec) || ec)
        return false;
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    std::string text;
    try {
        text.assign(std::istreambuf_iterator<char>(in),
                    std::istreambuf_iterator<char>());
    } catch (const std::exception&) {
        return false;
    }

    bool any = false;
    std::string value;
    if (configStringValue(text, "language", value)) {
        i18n::Lang lang;
        if (i18n::parseLanguage(value, lang)) {
            out.lang = lang;
            out.hasLanguage = true;
            any = true;
        }
    }
    if (configStringValue(text, "theme", value)) {
        Theme theme;
        if (parseThemeCode(value, theme)) {
            out.theme = theme;
            any = true;
        }
    }
    bool highContrast = false;
    if (configBoolValue(text, "highContrast", highContrast)) {
        out.highContrast = highContrast;
        any = true;
    }
    bool animations = true;
    if (configBoolValue(text, "animations", animations)) {
        out.animations = animations;
        any = true;
    }
    return any;
}

static bool writeConfig(const fs::path& path, i18n::Lang lang, Theme theme,
                        bool highContrast, bool animations) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out << "{\n  \"language\": \"" << i18n::languageCode(lang)
        << "\",\n  \"theme\": \"" << themeCode(theme)
        << "\",\n  \"highContrast\": "
        << (highContrast ? "true" : "false")
        << ",\n  \"animations\": "
        << (animations ? "true" : "false") << "\n}\n";
    out.close();
    return !out.fail();
}

static std::string sanitize(const std::string& s) {
    std::string out;
    mbstate_t st{};
    const char* p = s.data();
    size_t n = s.size();
    while (n > 0) {
        wchar_t wc = 0;
        size_t r = mbrtowc(&wc, p, n, &st);
        if (r == (size_t)-1) {
            out += '?';
            std::memset(&st, 0, sizeof(st));
            ++p;
            --n;
            continue;
        }
        if (r == (size_t)-2) {
            out += '?';
            break;
        }
        if (r == 0) {
            out += ' ';
            ++p;
            --n;
            continue;
        }
        if (wc < 32 || wc == 127)
            out += ' ';
        else
            out.append(p, r);
        p += r;
        n -= r;
    }
    return out;
}

static int utf8Cols(const std::string& s) {
    mbstate_t st{};
    int w = 0;
    const char* p = s.data();
    size_t n = s.size();
    while (n > 0) {
        wchar_t wc = 0;
        size_t r = mbrtowc(&wc, p, n, &st);
        if (r == (size_t)-1) {
            std::memset(&st, 0, sizeof(st));
            ++p;
            --n;
            w += 1;
            continue;
        }
        if (r == (size_t)-2) {
            w += 1;
            break;
        }
        if (r == 0) {
            ++p;
            --n;
            continue;
        }
        int cw = plat::charWidth(wc);
        if (cw < 0)
            cw = 0;
        w += cw;
        p += r;
        n -= r;
    }
    return w;
}

static std::string utf8Clip(const std::string& s, int maxCols) {
    if (maxCols <= 0)
        return "";
    if (utf8Cols(s) <= maxCols)
        return s;
    int target = maxCols - 1;
    std::string out;
    int w = 0;
    mbstate_t st{};
    const char* p = s.data();
    size_t n = s.size();
    while (n > 0) {
        wchar_t wc = 0;
        size_t r = mbrtowc(&wc, p, n, &st);
        if (r == (size_t)-1 || r == (size_t)-2 || r == 0)
            break;
        int cw = plat::charWidth(wc);
        if (cw < 0)
            cw = 0;
        if (w + cw > target)
            break;
        out.append(p, r);
        w += cw;
        p += r;
        n -= r;
    }
    out += "…";
    return out;
}

static std::string fitCols(const std::string& s, int w) {
    if (w <= 0)
        return "";
    std::string t = utf8Clip(s, w);
    int cw = utf8Cols(t);
    if (cw < w)
        t.append((size_t)(w - cw), ' ');
    return t;
}

static std::string fitRight(const std::string& s, int w) {
    if (w <= 0)
        return "";
    std::string t = utf8Clip(s, w);
    int cw = utf8Cols(t);
    if (cw < w)
        return std::string((size_t)(w - cw), ' ') + t;
    return t;
}

static std::string centerCols(const std::string& s, int w) {
    int cw = utf8Cols(s);
    if (cw >= w)
        return utf8Clip(s, w);
    int left = (w - cw) / 2;
    return std::string((size_t)left, ' ') + s;
}

static void wput(WINDOW* win, int y, int x, int w, const std::string& text, chtype attr = 0) {
    if (!win || w <= 0)
        return;
    int maxw = getmaxx(win) - x;
    if (maxw <= 0)
        return;
    if (w > maxw)
        w = maxw;
    std::string t = fitCols(text, w);
    wattron(win, attr);
    mvwaddnstr(win, y, x, t.c_str(), (int)t.size());
    wattroff(win, attr);
}

#if defined(PDC_WIDE) || (defined(NCURSES_WIDECHAR) && NCURSES_WIDECHAR)
#define TEXPLORER_WIDE_CELLS 1
#else
#define TEXPLORER_WIDE_CELLS 0
#endif

static void drawTintMask(int y, int x, int h, int w, chtype attr) {
    if (h <= 0 || w <= 0)
        return;
    int x2 = x + w;
#if TEXPLORER_WIDE_CELLS
    short pair = (short)PAIR_NUMBER(attr);
    attr_t extra = (attr_t)(attr & (A_BOLD | A_UNDERLINE | A_DIM));
    for (int yy = y; yy < y + h; ++yy) {
        for (int xx = x; xx < x2;) {
            cchar_t cc;
            if (mvwin_wch(stdscr, yy, xx, &cc) != OK) {
                ++xx;
                continue;
            }
            wchar_t wc[16] = {};
            attr_t oldAttrs = 0;
            short oldPair = 0;
            if (getcchar(&cc, wc, &oldAttrs, &oldPair, nullptr) != OK ||
                wc[0] == L'\0') {
                ++xx;
                continue;
            }
            int cw = plat::charWidth(wc[0]);
            if (cw < 1)
                cw = 1;
            attr_t keep = oldAttrs & (A_BOLD | A_UNDERLINE | A_ALTCHARSET);
            if (xx + cw > x2) {
                cchar_t sp;
                wchar_t spw[2] = {L' ', L'\0'};
                if (setcchar(&sp, spw, keep | extra, pair, nullptr) == OK)
                    mvwadd_wch(stdscr, yy, xx, &sp);
                ++xx;
                continue;
            }
            cchar_t out;
            if (setcchar(&out, wc, keep | extra, pair, nullptr) == OK)
                mvwadd_wch(stdscr, yy, xx, &out);
            xx += cw;
        }
    }
#else
    for (int yy = y; yy < y + h; ++yy)
        for (int xx = x; xx < x2; ++xx)
            wput(stdscr, yy, xx, 1, " ", attr);
#endif
}

static void enableMouseMotion() {
    plat::enableMouseMotion();
}

static void disableMouseMotion() {
    plat::disableMouseMotion();
}

static std::string toUtf8(wchar_t wc) {
    char buf[MB_LEN_MAX];
    mbstate_t st{};
    size_t n = wcrtomb(buf, wc, &st);
    if (n == (size_t)-1)
        return "";
    return std::string(buf, n);
}

static size_t prevUtf8Pos(const std::string& s, size_t pos) {
    if (pos == 0 || s.empty())
        return 0;
    if (pos > s.size())
        pos = s.size();
    size_t i = pos - 1;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80)
        --i;
    return i;
}

static size_t nextUtf8Pos(const std::string& s, size_t pos) {
    if (pos >= s.size())
        return s.size();
    ++pos;
    while (pos < s.size() && ((unsigned char)s[pos] & 0xC0) == 0x80)
        ++pos;
    return pos;
}

static std::string fitLeftCols(const std::string& s, int w) {
    if (w <= 0)
        return "";
    if (utf8Cols(s) <= w)
        return fitCols(s, w);
    std::string out = "…";
    int used = 1;
    size_t pos = s.size();
    while (pos > 0) {
        size_t prev = prevUtf8Pos(s, pos);
        int cw = utf8Cols(s.substr(prev, pos - prev));
        if (used + cw > w)
            break;
        used += cw;
        pos = prev;
    }
    out += s.substr(pos);
    return fitCols(out, w);
}

static std::string asciiLower(std::string s) {
    for (char& c : s)
        c = (char)tolower((unsigned char)c);
    return s;
}

static void drawInput(WINDOW* win, int y, int x, int width,
                      const std::string& raw, size_t cursor, chtype attr) {
    if (!win || width <= 0)
        return;
    std::string s = sanitize(raw);
    if (cursor > s.size())
        cursor = s.size();

    std::vector<size_t> bpos;
    bpos.push_back(0);
    size_t p = 0;
    while (p < s.size()) {
        p = nextUtf8Pos(s, p);
        bpos.push_back(p);
    }
    size_t ci = 0;
    while (ci < bpos.size() && bpos[ci] < cursor)
        ++ci;
    if (ci >= bpos.size())
        ci = bpos.size() - 1;
    cursor = bpos[ci];

    bool hasChar = ci + 1 < bpos.size();
    std::string cursorText = " ";
    size_t afterIdx = ci;
    int cursorCols = 1;
    if (hasChar) {
        std::string ch = s.substr(bpos[ci], bpos[ci + 1] - bpos[ci]);
        int cw = utf8Cols(ch);
        if (cw > 0 && cw <= width) {
            cursorText = ch;
            cursorCols = cw;
        }
        afterIdx = ci + 1;
    }

    int rem = width - cursorCols;
    int totalBefore = utf8Cols(s.substr(0, cursor));
    size_t afterPos = bpos[afterIdx];
    int totalAfter = utf8Cols(s.substr(afterPos));
    int rightBudget = std::min(totalAfter, rem / 2);
    int leftBudget = rem - rightBudget;
    if (leftBudget > totalBefore) {
        rightBudget = std::min(totalAfter, rightBudget + (leftBudget - totalBefore));
        leftBudget = std::min(totalBefore, rem - rightBudget);
    }

    size_t li = ci;
    int usedLeft = 0;
    while (li > 0) {
        int w = utf8Cols(s.substr(bpos[li - 1], bpos[li] - bpos[li - 1]));
        if (usedLeft + w > leftBudget)
            break;
        --li;
        usedLeft += w;
    }
    size_t ri = afterIdx;
    int usedRight = 0;
    while (ri + 1 < bpos.size()) {
        int w = utf8Cols(s.substr(bpos[ri], bpos[ri + 1] - bpos[ri]));
        if (usedRight + w > rem - usedLeft)
            break;
        ++ri;
        usedRight += w;
    }

    wput(win, y, x, width, "", attr);
    int col = x;
    std::string before = s.substr(bpos[li], cursor - bpos[li]);
    if (!before.empty()) {
        int bw = utf8Cols(before);
        wput(win, y, col, bw, before, attr);
        col += bw;
    }
    wput(win, y, col, cursorCols, cursorText, attr ^ A_REVERSE);
    col += cursorCols;
    std::string after = s.substr(bpos[afterIdx], bpos[ri] - bpos[afterIdx]);
    if (!after.empty()) {
        int aw = utf8Cols(after);
        wput(win, y, col, aw, after, attr);
    }
}

static std::string humanSize(uintmax_t n) {
    const char* units[] = {"B", "KB", "MB", "GB", "TB", "PB"};
    double v = (double)n;
    int i = 0;
    while (v >= 1024.0 && i < 5) {
        v /= 1024.0;
        i++;
    }
    char buf[64];
    if (i == 0)
        std::snprintf(buf, sizeof(buf), "%llu B", (unsigned long long)n);
    else
        std::snprintf(buf, sizeof(buf), "%.1f %s", v, units[i]);
    return std::string(buf);
}

static std::string formatTime(std::time_t t) {
    std::tm tm{};
    if (t <= 0 || !plat::localTime(t, tm))
        return "";
    char buf[64];
    std::strftime(buf, sizeof(buf), "%Y/%m/%d %H:%M", &tm);
    return std::string(buf);
}

static std::string typeFor(const fs::path& p, bool isDir, bool isLink) {
    if (isLink)
        return i18n::tr(isDir ? i18n::Key::FolderShortcut : i18n::Key::Shortcut);
    if (isDir)
        return i18n::tr(i18n::Key::Folder);
    std::string ext = plat::pathToUtf8(p.extension());
    if (!ext.empty() && ext[0] == '.')
        ext.erase(ext.begin());
    ext = asciiLower(ext);
    static const std::unordered_map<std::string, i18n::Key> types = {
        {"txt", i18n::Key::TypeText},       {"md", i18n::Key::TypeMarkdown},
        {"pdf", i18n::Key::TypePDF},        {"doc", i18n::Key::TypeWord},
        {"docx", i18n::Key::TypeWord},      {"xls", i18n::Key::TypeExcel},
        {"xlsx", i18n::Key::TypeExcel},     {"ppt", i18n::Key::TypePowerPoint},
        {"pptx", i18n::Key::TypePowerPoint}, {"png", i18n::Key::TypeImage},
        {"jpg", i18n::Key::TypeImage},      {"jpeg", i18n::Key::TypeImage},
        {"gif", i18n::Key::TypeImage},      {"bmp", i18n::Key::TypeImage},
        {"webp", i18n::Key::TypeImage},     {"svg", i18n::Key::TypeImage},
        {"mp4", i18n::Key::TypeVideo},      {"mkv", i18n::Key::TypeVideo},
        {"avi", i18n::Key::TypeVideo},      {"mov", i18n::Key::TypeVideo},
        {"mp3", i18n::Key::TypeAudio},      {"flac", i18n::Key::TypeAudio},
        {"wav", i18n::Key::TypeAudio},      {"ogg", i18n::Key::TypeAudio},
        {"zip", i18n::Key::TypeArchive},    {"7z", i18n::Key::TypeArchive},
        {"rar", i18n::Key::TypeArchive},    {"tar", i18n::Key::TypeArchive},
        {"gz", i18n::Key::TypeArchive},     {"xz", i18n::Key::TypeArchive},
        {"c", i18n::Key::TypeCSource},      {"h", i18n::Key::TypeCHeader},
        {"cpp", i18n::Key::TypeCppSource},  {"cc", i18n::Key::TypeCppSource},
        {"cxx", i18n::Key::TypeCppSource},  {"hpp", i18n::Key::TypeCppHeader},
        {"py", i18n::Key::TypePython},      {"js", i18n::Key::TypeJavaScript},
        {"ts", i18n::Key::TypeTypeScript},  {"sh", i18n::Key::TypeShell},
        {"json", i18n::Key::TypeJSON},      {"html", i18n::Key::TypeHTML},
        {"htm", i18n::Key::TypeHTML},       {"css", i18n::Key::TypeStylesheet},
        {"exe", i18n::Key::TypeApplication},{"iso", i18n::Key::TypeDiskImage},
    };
    auto it = types.find(ext);
    if (it != types.end())
        return i18n::tr(it->second);
    if (ext.empty())
        return i18n::tr(i18n::Key::File);
    for (char& c : ext)
        c = (char)toupper((unsigned char)c);
    return i18n::tf(i18n::Key::TypeGeneric, ext.c_str());
}

static std::vector<std::string> wrapText(const std::string& s, int width) {
    std::vector<std::string> lines;
    if (width < 1)
        width = 1;
    std::string cur;
    int curW = 0;
    mbstate_t st{};
    const char* p = s.data();
    size_t n = s.size();
    while (n > 0) {
        wchar_t wc = 0;
        size_t r = mbrtowc(&wc, p, n, &st);
        if (r == (size_t)-1) {
            std::memset(&st, 0, sizeof(st));
            if (curW + 1 > width && curW > 0) {
                lines.push_back(cur);
                cur.clear();
                curW = 0;
            }
            cur += '?';
            curW += 1;
            ++p;
            --n;
            continue;
        }
        if (r == (size_t)-2)
            break;
        if (r == 0) {
            ++p;
            --n;
            continue;
        }
        if (wc == L'\n') {
            lines.push_back(cur);
            cur.clear();
            curW = 0;
            p += r;
            n -= r;
            continue;
        }
        if (wc < 32 || wc == 127) {
            p += r;
            n -= r;
            continue;
        }
        int cw = plat::charWidth(wc);
        if (cw < 0)
            cw = 0;
        if (curW + cw > width && curW > 0) {
            lines.push_back(cur);
            cur.clear();
            curW = 0;
        }
        cur.append(p, r);
        curW += cw;
        p += r;
        n -= r;
    }
    lines.push_back(cur);
    return lines;
}

static fs::path normPath(const fs::path& p) {
    std::error_code ec;
    fs::path q = fs::weakly_canonical(p, ec);
    if (!ec)
        return q;
    fs::path a = fs::absolute(p, ec);
    return ec ? p : a;
}

static bool pathEqual(const fs::path& a, const fs::path& b) {
#ifdef _WIN32
    std::string sa = plat::pathToUtf8(a);
    std::string sb = plat::pathToUtf8(b);
    return plat::caseCmp(sa.c_str(), sb.c_str()) == 0;
#else
    return a == b;
#endif
}

static bool samePath(const fs::path& a, const fs::path& b) {
    return pathEqual(normPath(a), normPath(b));
}

static bool samePathFast(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    fs::path aa = fs::absolute(a, ec);
    if (ec) {
        ec.clear();
        aa = a;
    }
    fs::path bb = fs::absolute(b, ec);
    if (ec)
        bb = b;
    return pathEqual(aa.lexically_normal(), bb.lexically_normal());
}

static bool isSubPath(const fs::path& child, const fs::path& parent) {
    fs::path c = normPath(child);
    fs::path p = normPath(parent);
    auto ci = c.begin();
    auto pi = p.begin();
    for (; pi != p.end(); ++pi, ++ci) {
        if (ci == c.end() || !pathEqual(*ci, *pi))
            return false;
    }
    return true;
}

static std::string urlEncodePath(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' ||
                    c == '~' || c == '/';
        if (safe) {
            out.push_back((char)c);
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 0x0F]);
        }
    }
    return out;
}

static int hexValue(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static std::string urlDecodePath(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            int hi = hexValue(s[i + 1]);
            int lo = hexValue(s[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back((char)(hi * 16 + lo));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i]);
    }
    return out;
}

static std::string deletionDate() {
    std::time_t now = std::time(nullptr);
    std::tm tmv{};
    plat::localTime(now, tmv);
    char buf[32] = {};
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%S", &tmv);
    return buf;
}

static bool writeTrashInfo(const fs::path& infoPath, const fs::path& original) {
    std::ofstream out(infoPath, std::ios::binary | std::ios::trunc);
    if (!out)
        return false;
    out << "[Trash Info]\n";
    out << "Path=" << urlEncodePath(plat::pathToUtf8(original)) << "\n";
    out << "DeletionDate=" << deletionDate() << "\n";
    out.flush();
    return out.good();
}

static bool readTrashInfo(const fs::path& infoPath, fs::path& original) {
    std::ifstream in(infoPath, std::ios::binary);
    if (!in)
        return false;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (line.rfind("Path=", 0) == 0) {
            std::string decoded = urlDecodePath(line.substr(5));
            if (decoded.empty())
                return false;
            original = plat::pathFromUtf8(decoded);
            return true;
        }
    }
    return false;
}

static bool movePath(const fs::path& src, const fs::path& dst, std::error_code& ec) {
    ec.clear();
    fs::rename(src, dst, ec);
    if (!ec)
        return true;
    ec.clear();
    fs::copy(src, dst, fs::copy_options::recursive | fs::copy_options::copy_symlinks, ec);
    if (ec)
        return false;
    std::error_code e2;
    fs::remove_all(src, e2);
    if (e2) {
        ec = e2;
        return false;
    }
    return true;
}

static std::string uniqueNameInDir(const fs::path& dir, const std::string& base) {
    std::error_code ec;
    if (!fs::exists(plat::joinPath(dir, base), ec))
        return base;
    for (int i = 2; i < 10000; ++i) {
        std::string n = base + " (" + std::to_string(i) + ")";
        if (!fs::exists(plat::joinPath(dir, n), ec))
            return n;
    }
    return base;
}

static std::string uniqueCopyNameInDir(const fs::path& dir,
                                       const std::string& filename,
                                       const std::string& suffix,
                                       const std::set<std::string>* reserved = nullptr) {
    auto available = [&](const std::string& name) {
        std::error_code ec;
        if (fs::exists(plat::joinPath(dir, name), ec))
            return false;
        if (reserved &&
            reserved->count(plat::pathToUtf8(plat::joinPath(dir, name))))
            return false;
        return true;
    };
    fs::path fp = plat::pathFromUtf8(filename);
    std::string stem = plat::pathToUtf8(fp.stem());
    std::string ext = plat::pathToUtf8(fp.extension());
    std::string base = stem + suffix + ext;
    if (available(base))
        return base;
    for (int i = 2; i < 10000; ++i) {
        std::string n = stem + suffix + " (" + std::to_string(i) + ")" + ext;
        if (available(n))
            return n;
    }
    return base;
}

static std::string uniqueTrashNameIn(const fs::path& files, const fs::path& info,
                                     const std::string& filename) {
    auto exists = [&](const std::string& n) {
        std::error_code e;
        return fs::exists(plat::joinPath(files, n), e) ||
               fs::exists(plat::joinPath(info, n + ".trashinfo"), e);
    };
    if (!exists(filename))
        return filename;
    fs::path fp = plat::pathFromUtf8(filename);
    std::string stem = plat::pathToUtf8(fp.stem());
    std::string ext = plat::pathToUtf8(fp.extension());
    if (stem.empty())
        stem = filename;
    for (int i = 2; i < 10000; ++i) {
        std::string n = stem + " (" + std::to_string(i) + ")" + ext;
        if (!exists(n))
            return n;
    }
    return filename + "." + std::to_string((long)std::time(nullptr));
}

class BinWriter {
public:
    explicit BinWriter(const fs::path& p) : out_(p, std::ios::binary | std::ios::trunc) {
        ok_ = out_.good();
    }

    bool ok() const {
        return ok_;
    }

    void bytes(const char* data, std::size_t n) {
        if (!ok_)
            return;
        if (n > 0)
            out_.write(data, (std::streamsize)n);
        if (!out_)
            ok_ = false;
    }

    void u8(uint8_t v) {
        bytes(reinterpret_cast<const char*>(&v), 1);
    }

    void u32(uint32_t v) {
        unsigned char b[4] = {(unsigned char)(v & 0xff), (unsigned char)((v >> 8) & 0xff),
                              (unsigned char)((v >> 16) & 0xff),
                              (unsigned char)((v >> 24) & 0xff)};
        bytes(reinterpret_cast<const char*>(b), 4);
    }

    void u64(uint64_t v) {
        for (int i = 0; i < 8; ++i)
            u8((uint8_t)((v >> (i * 8)) & 0xff));
    }

    void boolean(bool v) {
        u8(v ? 1 : 0);
    }

    void str(const std::string& s) {
        u64((uint64_t)s.size());
        bytes(s.data(), s.size());
    }

    void path(const fs::path& p) {
        str(plat::pathToUtf8(p));
    }

private:
    std::ofstream out_;
    bool ok_ = false;
};

class BinReader {
public:
    explicit BinReader(const fs::path& p) : in_(p, std::ios::binary) {
        ok_ = in_.good();
    }

    bool ok() const {
        return ok_;
    }

    void bytes(char* data, std::size_t n) {
        if (!ok_ || n == 0)
            return;
        in_.read(data, (std::streamsize)n);
        if (!in_ || (std::size_t)in_.gcount() != n)
            ok_ = false;
    }

    bool u8(uint8_t& v) {
        char c = 0;
        bytes(&c, 1);
        if (!ok_)
            return false;
        v = (uint8_t)(unsigned char)c;
        return true;
    }

    bool u32(uint32_t& v) {
        unsigned char b[4] = {};
        bytes(reinterpret_cast<char*>(b), 4);
        if (!ok_)
            return false;
        v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) |
            ((uint32_t)b[3] << 24);
        return true;
    }

    bool u64(uint64_t& v) {
        v = 0;
        for (int i = 0; i < 8; ++i) {
            uint8_t b = 0;
            if (!u8(b))
                return false;
            v |= ((uint64_t)b) << (i * 8);
        }
        return true;
    }

    bool boolean(bool& v) {
        uint8_t b = 0;
        if (!u8(b))
            return false;
        v = b != 0;
        return true;
    }

    bool str(std::string& out) {
        uint64_t n = 0;
        if (!u64(n) || n > (uint64_t)64 * 1024 * 1024) {
            ok_ = false;
            return false;
        }
        out.assign((std::size_t)n, '\0');
        bytes(out.empty() ? nullptr : &out[0], out.size());
        return ok_;
    }

    bool path(fs::path& out) {
        std::string s;
        if (!str(s))
            return false;
        out = plat::pathFromUtf8(s);
        return true;
    }

private:
    std::ifstream in_;
    bool ok_ = false;
};

enum class TaskState { Running, Done, Failed };
enum class TaskKind { Paste, MoveToTrash, PermanentDelete, Restore, EmptyTrash };

struct TaskInfo {
    int id = 0;
    TaskKind kind = TaskKind::Paste;
    std::string title;
    TaskState state = TaskState::Running;
    std::size_t total = 0;
    std::size_t done = 0;
    std::size_t skipped = 0;
    std::size_t failed = 0;
    std::string error;
};

struct TaskJobPlan {
    fs::path src;
    fs::path dst;
    bool replace = false;
};

struct TaskJob {
    TaskKind kind = TaskKind::Paste;
    std::string title;
    bool cut = false;
    std::size_t skipped = 0;
    std::size_t failed = 0;
    std::vector<fs::path> items;
    std::vector<TaskJobPlan> plan;
    fs::path filesDir;
    fs::path infoDir;
    fs::path homeDir;
};

struct TaskRecord {
    TaskInfo info;
    fs::path statusPath;
};

static bool replaceFileAtomic(const fs::path& tmp, const fs::path& dst) {
    std::error_code ec;
    fs::rename(tmp, dst, ec);
    if (!ec)
        return true;
    std::error_code ignore;
    fs::remove(dst, ignore);
    ec.clear();
    fs::rename(tmp, dst, ec);
    if (ec) {
        fs::remove(tmp, ignore);
        return false;
    }
    return true;
}

static bool writeTaskStatusFile(const fs::path& path, const TaskInfo& info) {
    fs::path tmp = path;
    tmp += ".tmp";
    {
        BinWriter w(tmp);
        w.str("TEXTSK1");
        w.u32((uint32_t)info.state);
        w.u64((uint64_t)info.total);
        w.u64((uint64_t)info.done);
        w.u64((uint64_t)info.skipped);
        w.u64((uint64_t)info.failed);
        w.str(info.error);
        if (!w.ok())
            return false;
    }
    return replaceFileAtomic(tmp, path);
}

enum class StatusRead { Ok, Missing, Invalid };

static StatusRead readTaskStatusFile(const fs::path& path, TaskInfo& info) {
    std::error_code ec;
    if (!fs::exists(path, ec))
        return StatusRead::Missing;
    BinReader r(path);
    if (!r.ok())
        return StatusRead::Invalid;
    std::string magic;
    uint32_t state = 0;
    uint64_t total = 0, done = 0, skipped = 0, failed = 0;
    std::string error;
    if (!r.str(magic) || magic != "TEXTSK1" || !r.u32(state) || state > 2 ||
        !r.u64(total) || !r.u64(done) || !r.u64(skipped) || !r.u64(failed) ||
        !r.str(error))
        return StatusRead::Invalid;
    info.state = (TaskState)state;
    info.total = (std::size_t)total;
    info.done = (std::size_t)done;
    info.skipped = (std::size_t)skipped;
    info.failed = (std::size_t)failed;
    info.error = error;
    return StatusRead::Ok;
}

static bool writeTaskJobFile(const fs::path& path, const TaskJob& job) {
    fs::path tmp = path;
    tmp += ".tmp";
    {
        BinWriter w(tmp);
        w.str("TEXTJOB1");
        w.u32((uint32_t)job.kind);
        w.str(job.title);
        w.boolean(job.cut);
        w.u64((uint64_t)job.skipped);
        w.u64((uint64_t)job.failed);
        w.path(job.filesDir);
        w.path(job.infoDir);
        w.path(job.homeDir);
        w.u64((uint64_t)job.items.size());
        for (const fs::path& p : job.items)
            w.path(p);
        w.u64((uint64_t)job.plan.size());
        for (const TaskJobPlan& item : job.plan) {
            w.path(item.src);
            w.path(item.dst);
            w.boolean(item.replace);
        }
        if (!w.ok())
            return false;
    }
    return replaceFileAtomic(tmp, path);
}

static bool readTaskJobFile(const fs::path& path, TaskJob& job) {
    BinReader r(path);
    if (!r.ok())
        return false;
    std::string magic;
    uint32_t kind = 0;
    uint64_t skipped = 0, failed = 0;
    if (!r.str(magic) || magic != "TEXTJOB1" || !r.u32(kind) || kind > 4 ||
        !r.str(job.title) || !r.boolean(job.cut) || !r.u64(skipped) ||
        !r.u64(failed) || !r.path(job.filesDir) || !r.path(job.infoDir) ||
        !r.path(job.homeDir))
        return false;
    job.kind = (TaskKind)kind;
    job.skipped = (std::size_t)skipped;
    job.failed = (std::size_t)failed;
    uint64_t count = 0;
    if (!r.u64(count) || count > 10000000)
        return false;
    job.items.clear();
    job.items.reserve((std::size_t)count);
    for (uint64_t i = 0; i < count; ++i) {
        fs::path p;
        if (!r.path(p))
            return false;
        job.items.push_back(std::move(p));
    }
    if (!r.u64(count) || count > 10000000)
        return false;
    job.plan.clear();
    job.plan.reserve((std::size_t)count);
    for (uint64_t i = 0; i < count; ++i) {
        TaskJobPlan item;
        if (!r.path(item.src) || !r.path(item.dst) || !r.boolean(item.replace))
            return false;
        job.plan.push_back(std::move(item));
    }
    return r.ok();
}

struct ShelvedSession {
    fs::path file;
    std::time_t savedAt = 0;
    std::string location;
    std::size_t tabCount = 0;
    std::size_t runningTasks = 0;
};

static bool readSessionMeta(const fs::path& path, ShelvedSession& out) {
    BinReader r(path);
    if (!r.ok())
        return false;
    std::string magic;
    uint32_t version = 0;
    uint64_t savedAt = 0, tabs = 0, tasks = 0;
    std::string location;
    if (!r.str(magic) || magic != "TEXTSES1" || !r.u32(version) || version != 2 ||
        !r.u64(savedAt) || !r.str(location) || !r.u64(tabs) || !r.u64(tasks))
        return false;
    if (tabs == 0 || tabs > 10000 || tasks > 100000)
        return false;
    out.file = path;
    out.savedAt = (std::time_t)savedAt;
    out.location = location;
    out.tabCount = (std::size_t)tabs;
    out.runningTasks = (std::size_t)tasks;
    return true;
}

static std::vector<ShelvedSession> listShelvedSessions() {
    std::vector<ShelvedSession> out;
    std::error_code ec;
    fs::directory_iterator it(sessionsDirPath(), ec), end;
    while (!ec && it != end) {
        std::error_code e;
        if (it->is_regular_file(e) && it->path().extension() == ".session") {
            ShelvedSession meta;
            if (readSessionMeta(it->path(), meta))
                out.push_back(std::move(meta));
        }
        it.increment(ec);
    }
    std::sort(out.begin(), out.end(), [](const ShelvedSession& a, const ShelvedSession& b) {
        if (a.savedAt != b.savedAt)
            return a.savedAt > b.savedAt;
        return plat::pathToUtf8(a.file) > plat::pathToUtf8(b.file);
    });
    return out;
}

static fs::path uniqueStateFile(const fs::path& dir, const std::string& tag, int id,
                                const std::string& ext) {
    long long now = (long long)std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::system_clock::now().time_since_epoch())
                        .count();
    std::string base = tag + "-" + std::to_string(now) + "-" + std::to_string(id);
    for (int n = 1; n < 10000; ++n) {
        std::string name = base + (n == 1 ? "" : "-" + std::to_string(n)) + ext;
        fs::path p = plat::joinPath(dir, name);
        std::error_code ec;
        if (!fs::exists(p, ec))
            return p;
    }
    return plat::joinPath(dir, base + "-" + std::to_string(std::time(nullptr)) + ext);
}

class TaskManager {
public:
    int startJob(TaskKind kind, const std::string& title, const TaskJob& job) {
        int id = nextId_++;
        TaskInfo info;
        info.id = id;
        info.kind = kind;
        info.title = title;
        if (kind == TaskKind::Paste)
            info.total = job.plan.size();
        else
            info.total = job.items.size();
        info.skipped = job.skipped;
        info.failed = job.failed;

        std::error_code ec;
        fs::create_directories(tasksDirPath(), ec);
        if (ec) {
            info.state = TaskState::Failed;
            info.error = i18n::tr(i18n::Key::TaskStartFailed);
            entries_.push_back({info, fs::path()});
            refresh_ = true;
            return id;
        }

        fs::path jobPath = uniqueStateFile(tasksDirPath(), "job", id, ".job");
        fs::path statusPath = uniqueStateFile(tasksDirPath(), "task", id, ".status");

        if (!writeTaskStatusFile(statusPath, info) || !writeTaskJobFile(jobPath, job)) {
            std::error_code ignore;
            fs::remove(jobPath, ignore);
            fs::remove(statusPath, ignore);
            info.state = TaskState::Failed;
            info.error = i18n::tr(i18n::Key::TaskStartFailed);
            entries_.push_back({info, fs::path()});
            refresh_ = true;
            return id;
        }

        std::vector<std::string> args;
        args.push_back(plat::pathToUtf8(plat::executablePath()));
        args.push_back("--task-runner");
        args.push_back(plat::pathToUtf8(jobPath));
        args.push_back(plat::pathToUtf8(statusPath));
        if (!plat::spawnDetached(args)) {
            std::error_code ignore;
            fs::remove(jobPath, ignore);
            fs::remove(statusPath, ignore);
            info.state = TaskState::Failed;
            info.error = i18n::tr(i18n::Key::TaskStartFailed);
            writeTaskStatusFile(statusPath, info);
        }
        entries_.push_back({info, statusPath});
        refresh_ = true;
        return id;
    }

    std::vector<TaskInfo> snapshot() {
        pollStatus();
        std::vector<TaskInfo> out;
        out.reserve(entries_.size());
        for (const Entry& e : entries_)
            out.push_back(e.info);
        return out;
    }

    int runningCount() {
        pollStatus();
        int n = 0;
        for (const Entry& e : entries_) {
            if (e.info.state == TaskState::Running)
                n++;
        }
        return n;
    }

    bool consumeRefresh() {
        bool r = refresh_;
        refresh_ = false;
        return r;
    }

    void setKeepRunningOnExit(bool keep) {
        keepOnExit_ = keep;
    }

    std::vector<TaskRecord> exportRecords() {
        pollStatus();
        std::vector<TaskRecord> out;
        out.reserve(entries_.size());
        for (const Entry& e : entries_)
            out.push_back({e.info, e.statusPath});
        return out;
    }

    void importRecords(const std::vector<TaskRecord>& records) {
        entries_.clear();
        nextId_ = 1;
        refresh_ = false;
        for (const TaskRecord& rec : records) {
            Entry e;
            e.info = rec.info;
            e.statusPath = rec.statusPath;
            if (e.info.id >= nextId_)
                nextId_ = e.info.id + 1;
            entries_.push_back(std::move(e));
        }
        pollStatus();
    }

    ~TaskManager() {
        if (keepOnExit_)
            return;
        for (;;) {
            pollStatus();
            if (runningCount() == 0)
                break;
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
        }
        std::error_code ec;
        for (Entry& e : entries_) {
            if (!e.statusPath.empty())
                fs::remove(e.statusPath, ec);
            ec.clear();
        }
    }

private:
    struct Entry {
        TaskInfo info;
        fs::path statusPath;
        int readFailures = 0;
    };

    void pollStatus() {
        for (Entry& e : entries_) {
            if (e.info.state != TaskState::Running || e.statusPath.empty())
                continue;
            StatusRead res = readTaskStatusFile(e.statusPath, e.info);
            if (res == StatusRead::Ok) {
                e.readFailures = 0;
                if (e.info.state != TaskState::Running)
                    refresh_ = true;
            } else if (res == StatusRead::Invalid ||
                       ++e.readFailures >= 5) {
                e.info.state = TaskState::Failed;
                e.info.error = i18n::tr(i18n::Key::TaskRunnerLost);
                refresh_ = true;
            }
        }
    }

    std::vector<Entry> entries_;
    int nextId_ = 1;
    bool refresh_ = false;
    bool keepOnExit_ = false;
};

static int runTaskJob(const fs::path& jobPath, const fs::path& statusPath) {
    TaskJob job;
    if (!readTaskJobFile(jobPath, job)) {
        TaskInfo info;
        info.state = TaskState::Failed;
        info.error = "invalid task job";
        writeTaskStatusFile(statusPath, info);
        std::error_code ignore;
        fs::remove(jobPath, ignore);
        return 1;
    }
    std::error_code ignore;
    fs::remove(jobPath, ignore);

    TaskInfo info;
    info.kind = job.kind;
    info.title = job.title;
    info.total = job.kind == TaskKind::Paste ? job.plan.size() : job.items.size();
    info.skipped = job.skipped;
    info.failed = job.failed;
    info.state = TaskState::Running;

    auto publish = [&]() {
        writeTaskStatusFile(statusPath, info);
    };
    publish();

    try {
        if (job.kind == TaskKind::Paste) {
            std::size_t done = 0, skip = job.skipped, fail = job.failed;
            for (const TaskJobPlan& item : job.plan) {
                std::error_code ec;
                if (item.replace) {
                    fs::remove_all(item.dst, ec);
                    if (ec) {
                        fail++;
                        info.done = done;
                        info.skipped = skip;
                        info.failed = fail;
                        publish();
                        continue;
                    }
                }
                ec.clear();
                if (job.cut) {
                    fs::rename(item.src, item.dst, ec);
                    if (ec) {
                        ec.clear();
                        fs::copy(item.src, item.dst,
                                 fs::copy_options::recursive |
                                     fs::copy_options::copy_symlinks,
                                 ec);
                        if (!ec) {
                            std::error_code e2;
                            fs::remove_all(item.src, e2);
                            if (e2)
                                ec = e2;
                        }
                    }
                } else {
                    fs::copy(item.src, item.dst,
                             fs::copy_options::recursive |
                                 fs::copy_options::copy_symlinks,
                             ec);
                }
                if (ec)
                    fail++;
                else
                    done++;
                info.done = done;
                info.skipped = skip;
                info.failed = fail;
                publish();
            }
        } else if (job.kind == TaskKind::MoveToTrash) {
            std::error_code ec;
            fs::create_directories(job.filesDir, ec);
            ec.clear();
            fs::create_directories(job.infoDir, ec);
            std::size_t done = 0, fail = 0;
            for (const fs::path& src : job.items) {
                std::error_code e;
                if (!fs::exists(src, e)) {
                    fail++;
                    info.done = done;
                    info.failed = fail;
                    publish();
                    continue;
                }
                fs::path original = src;
                std::error_code ae;
                fs::path abs = fs::absolute(src, ae);
                if (!ae)
                    original = abs;
                std::string name = uniqueTrashNameIn(
                    job.filesDir, job.infoDir, plat::pathToUtf8(src.filename()));
                fs::path dst = plat::joinPath(job.filesDir, name);
                if (!movePath(src, dst, e)) {
                    fail++;
                    info.done = done;
                    info.failed = fail;
                    publish();
                    continue;
                }
                fs::path infoPath = plat::joinPath(job.infoDir, name + ".trashinfo");
                if (!writeTrashInfo(infoPath, original)) {
                    std::error_code e2;
                    movePath(dst, src, e2);
                    fs::remove(infoPath, e2);
                    fail++;
                } else {
                    done++;
                }
                info.done = done;
                info.failed = fail;
                publish();
            }
        } else if (job.kind == TaskKind::PermanentDelete) {
            std::size_t done = 0, fail = 0;
            for (const fs::path& p : job.items) {
                std::error_code ec;
                fs::remove_all(p, ec);
                if (ec) {
                    fail++;
                } else {
                    std::error_code e2;
                    fs::remove(plat::joinPath(
                                   job.infoDir,
                                   plat::pathToUtf8(p.filename()) + ".trashinfo"),
                               e2);
                    done++;
                }
                info.done = done;
                info.failed = fail;
                publish();
            }
        } else if (job.kind == TaskKind::Restore) {
            std::size_t done = 0, fail = 0;
            for (const fs::path& src : job.items) {
                std::string name = plat::pathToUtf8(src.filename());
                fs::path infoPath = plat::joinPath(job.infoDir, name + ".trashinfo");
                fs::path original;
                if (!readTrashInfo(infoPath, original)) {
                    fail++;
                    info.done = done;
                    info.failed = fail;
                    publish();
                    continue;
                }
                std::error_code ec;
                fs::path parent = original.parent_path();
                if (parent.empty())
                    parent = original.root_path();
                if (parent.empty())
                    parent = job.homeDir;
                fs::create_directories(parent, ec);
                if (ec) {
                    fail++;
                    info.done = done;
                    info.failed = fail;
                    publish();
                    continue;
                }
                fs::path dst = original;
                if (fs::exists(dst, ec))
                    dst = plat::joinPath(
                        parent, uniqueNameInDir(parent, plat::pathToUtf8(original.filename())));
                ec.clear();
                if (!movePath(src, dst, ec)) {
                    fail++;
                    info.done = done;
                    info.failed = fail;
                    publish();
                    continue;
                }
                std::error_code e2;
                fs::remove(infoPath, e2);
                done++;
                info.done = done;
                info.failed = fail;
                publish();
            }
        } else if (job.kind == TaskKind::EmptyTrash) {
            std::size_t done = 0, fail = 0;
            auto clearDir = [&](const fs::path& dir) {
                std::error_code ec;
                fs::directory_iterator it(dir,
                                         fs::directory_options::skip_permission_denied,
                                         ec), end;
                while (!ec && it != end) {
                    std::error_code e;
                    fs::remove_all(it->path(), e);
                    if (e)
                        fail++;
                    else
                        done++;
                    it.increment(ec);
                    info.done = done;
                    info.failed = fail;
                    publish();
                }
            };
            clearDir(job.filesDir);
            clearDir(job.infoDir);
        }
        info.state = TaskState::Done;
        publish();
        return 0;
    } catch (const std::exception& e) {
        info.state = TaskState::Failed;
        info.error = e.what();
        publish();
        return 0;
    } catch (...) {
        info.state = TaskState::Failed;
        info.error = "unknown error";
        publish();
        return 0;
    }
}

static int dlgButtonW(const std::string& label) {
    return utf8Cols(label) + 4;
}

static void drawDlgButton(WINDOW* win, int y, int x, const std::string& label,
                          bool primary, bool hovered, chtype attrHover,
                          chtype attrSelHover) {
    std::string s = "[ " + label + " ]";
    chtype attr = 0;
    if (primary)
        attr = hovered ? (attrSelHover | A_BOLD) : A_REVERSE;
    else if (hovered)
        attr = attrHover | A_BOLD;
    wput(win, y, x, utf8Cols(s), s, attr);
}

struct Entry {
    std::string name;
    fs::path path;
    bool isDir = false;
    bool isLink = false;
    uintmax_t size = 0;
    std::time_t mtime = 0;
    std::string type;
};

struct DirLoadResult {
    std::uint64_t generation = 0;
    fs::path path;
    std::vector<Entry> entries;
    std::error_code error;
    std::string errorText;
    bool notDirectory = false;
    bool fallback = false;
    bool permissionDenied = false;
    fs::path deniedPath;
    bool freeOk = false;
    uintmax_t freeBytes = 0;
};

static bool isPermissionError(const std::error_code& ec) {
    return ec == std::errc::permission_denied ||
           ec == std::errc::operation_not_permitted;
}

static DirLoadResult loadDirectory(const fs::path& path, bool showHidden,
                                   bool fallback) {
    DirLoadResult result;
    result.path = path;
    try {
        std::error_code ec;
        if (!fs::is_directory(path, ec)) {
            if (isPermissionError(ec)) {
                result.permissionDenied = true;
                result.deniedPath = path;
            }
            if (fallback) {
                std::error_code ce;
                fs::path cwd = fs::current_path(ce);
                if (ce)
                    cwd = plat::homeDir();
                result.path = cwd;
                result.fallback = true;
                ec.clear();
                if (!fs::is_directory(cwd, ec)) {
                    result.notDirectory = true;
                    result.error = ec;
                    return result;
                }
            } else {
                result.notDirectory = true;
                result.error = ec;
                return result;
            }
        }

        fs::directory_iterator it(result.path, ec);
        fs::directory_iterator end;
        while (!ec && it != end) {
            fs::path p = it->path();
            std::string nm = plat::pathToUtf8(p.filename());
            if (!nm.empty() && (showHidden || !plat::isHidden(p))) {
                Entry e;
                e.name = nm;
                e.path = p;
                std::error_code e2;
                e.isDir = it->is_directory(e2);
                e2.clear();
                e.isLink = it->is_symlink(e2);
                plat::FileMeta meta = plat::statFile(p);
                if (meta.ok) {
                    e.size = meta.size;
                    e.mtime = meta.mtime;
                }
                result.entries.push_back(std::move(e));
            }
            it.increment(ec);
        }
        if (ec) {
            result.error = ec;
            if (isPermissionError(ec)) {
                result.permissionDenied = true;
                result.deniedPath = result.path;
            }
        }

        std::error_code se;
        fs::space_info sp = fs::space(result.path, se);
        result.freeOk = !se;
        result.freeBytes = se ? 0 : sp.available;
    } catch (const std::exception& e) {
        result.errorText = e.what();
    } catch (...) {
        result.errorText = "unknown error";
    }
    return result;
}

class DirectoryLoader {
public:
    ~DirectoryLoader() {
        for (Job& job : jobs_) {
            if (!job.future.valid())
                continue;
            try {
                job.future.get();
            } catch (...) {
            }
        }
    }

    bool request(const fs::path& path, bool showHidden,
                 std::uint64_t generation, bool fallback) {
        try {
            auto future = std::async(
                std::launch::async,
                [path, showHidden, fallback, generation]() {
                    DirLoadResult result =
                        loadDirectory(path, showHidden, fallback);
                    result.generation = generation;
                    return result;
                });
            jobs_.push_back(Job{generation, std::move(future)});
            return true;
        } catch (...) {
            return false;
        }
    }

    bool poll(DirLoadResult& out) {
        bool found = false;
        DirLoadResult best;
        for (auto it = jobs_.begin(); it != jobs_.end();) {
            if (it->future.wait_for(std::chrono::milliseconds(0)) !=
                std::future_status::ready) {
                ++it;
                continue;
            }
            try {
                DirLoadResult result = it->future.get();
                if (!found || result.generation > best.generation) {
                    best = std::move(result);
                    found = true;
                }
            } catch (const std::exception& e) {
                DirLoadResult result;
                result.generation = it->generation;
                result.errorText = e.what();
                if (!found || result.generation > best.generation) {
                    best = std::move(result);
                    found = true;
                }
            } catch (...) {
                DirLoadResult result;
                result.generation = it->generation;
                result.errorText = "unknown error";
                if (!found || result.generation > best.generation) {
                    best = std::move(result);
                    found = true;
                }
            }
            it = jobs_.erase(it);
        }
        if (found)
            out = std::move(best);
        return found;
    }

private:
    struct Job {
        std::uint64_t generation = 0;
        std::future<DirLoadResult> future;
    };

    std::vector<Job> jobs_;
};

struct PathCompletionResult {
    std::uint64_t generation = 0;
    std::string dirDisplay;
    std::string prefix;
    char sep = '/';
    std::vector<std::string> names;
    std::vector<char> dirs;
};

static PathCompletionResult loadPathCompletion(const fs::path& dir,
                                               const std::string& prefix) {
    PathCompletionResult result;
    try {
        std::string lowerPrefix = asciiLower(prefix);
        std::error_code ec;
        fs::directory_iterator it(
            dir, fs::directory_options::skip_permission_denied, ec);
        fs::directory_iterator end;
        while (!ec && it != end) {
            fs::path p = it->path();
            std::string nm = plat::pathToUtf8(p.filename());
            bool hidden = plat::isHidden(p);
            if ((!hidden || !prefix.empty()) &&
                asciiLower(nm).rfind(lowerPrefix, 0) == 0) {
                std::error_code e2;
                bool isDir = it->is_directory(e2);
                result.names.push_back(nm);
                result.dirs.push_back(isDir ? 1 : 0);
            }
            it.increment(ec);
        }
    } catch (...) {
    }
    return result;
}

class PathCompleter {
public:
    ~PathCompleter() {
        for (Job& job : jobs_) {
            if (!job.future.valid())
                continue;
            try {
                job.future.get();
            } catch (...) {
            }
        }
    }

    bool request(const fs::path& dir, const std::string& prefix,
                 const std::string& dirDisplay, char sep,
                 std::uint64_t generation) {
        try {
            auto future = std::async(
                std::launch::async,
                [dir, prefix, dirDisplay, sep, generation]() {
                    PathCompletionResult result =
                        loadPathCompletion(dir, prefix);
                    result.generation = generation;
                    result.dirDisplay = dirDisplay;
                    result.prefix = prefix;
                    result.sep = sep;
                    return result;
                });
            jobs_.push_back(Job{generation, std::move(future)});
            return true;
        } catch (...) {
            return false;
        }
    }

    bool poll(PathCompletionResult& out) {
        bool found = false;
        PathCompletionResult best;
        for (auto it = jobs_.begin(); it != jobs_.end();) {
            if (it->future.wait_for(std::chrono::milliseconds(0)) !=
                std::future_status::ready) {
                ++it;
                continue;
            }
            try {
                PathCompletionResult result = it->future.get();
                if (!found || result.generation > best.generation) {
                    best = std::move(result);
                    found = true;
                }
            } catch (...) {
            }
            it = jobs_.erase(it);
        }
        if (found)
            out = std::move(best);
        return found;
    }

private:
    struct Job {
        std::uint64_t generation = 0;
        std::future<PathCompletionResult> future;
    };

    std::vector<Job> jobs_;
};

static constexpr int kFxDurationMs = 180;

class WindowAnimator {
public:
    WindowAnimator(WINDOW* content, int y, int x, int w, int h, bool animate,
                   bool topDown = false)
        : content_(content), y_(y), x_(x), w_(w), h_(h), animate_(animate),
          topDown_(topDown) {
        if (!animate_ || !content_ || w_ <= 0 || h_ <= 0)
            return;
        bg_ = newwin(h_, w_, y_, x_);
        if (bg_ && copywin(curscr, bg_, y_, x_, 0, 0, h_ - 1, w_ - 1, FALSE) == ERR) {
            delwin(bg_);
            bg_ = nullptr;
        }
        if (!bg_)
            animate_ = false;
    }

    ~WindowAnimator() {
        if (stage_)
            delwin(stage_);
        if (bg_)
            delwin(bg_);
    }

    void present() {
        if (!animate_ || opened_) {
            wrefresh(content_);
            return;
        }
        if (!ensureStage()) {
            animate_ = false;
            wrefresh(content_);
            return;
        }
        const int frames = 10;
        for (int i = 1; i <= frames; ++i) {
            double t = (double)i / frames;
            t = t * t * (3.0 - 2.0 * t);
            int curH = std::clamp((int)std::lround(h_ * t), std::min(2, h_), h_);
            drawFrame(curH);
            if (i < frames)
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
        opened_ = true;
        wrefresh(content_);
    }

    void close() {
        if (!animate_ || !opened_)
            return;
        if (!ensureStage())
            return;
        const int frames = 10;
        for (int i = 1; i <= frames; ++i) {
            double t = (double)i / frames;
            t = t * t * (3.0 - 2.0 * t);
            int curH = (int)std::lround(h_ * (1.0 - t));
            if (curH < 2)
                curH = 0;
            drawFrame(curH);
            if (i < frames)
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
        }
        opened_ = false;
    }

private:
    bool ensureStage() {
        if (stage_)
            return true;
        stage_ = newwin(h_, w_, y_, x_);
        return stage_ != nullptr;
    }

    void drawFrame(int curH) {
        if (!stage_ || !bg_)
            return;
        copywin(bg_, stage_, 0, 0, 0, 0, h_ - 1, w_ - 1, FALSE);
        if (curH > 0 && content_) {
            curH = std::min(curH, h_);
            int srcY = topDown_ ? 0 : (h_ - curH) / 2;
            int dstY = topDown_ ? 0 : srcY;
            copywin(content_, stage_, srcY, 0, dstY, 0,
                    srcY + curH - 1, w_ - 1, FALSE);
        }
        wrefresh(stage_);
    }

    WINDOW* content_ = nullptr;
    WINDOW* bg_ = nullptr;
    WINDOW* stage_ = nullptr;
    int y_ = 0, x_ = 0, w_ = 0, h_ = 0;
    bool animate_ = false;
    bool opened_ = false;
    bool topDown_ = false;
};

class App {
public:
    explicit App(fs::path start, Theme theme = Theme::Dark,
                 bool highContrast = false, bool animations = true)
        : startPath(std::move(start)), theme(theme),
          highContrast(highContrast), animations(animations) {}

    void run();

private:
    enum class SortKey { Name, Date, Type, Size };
    enum Cmd {
        CMD_NONE,
        CMD_OPEN,
        CMD_NEWFOLDER,
        CMD_RENAME,
        CMD_DELETE,
        CMD_RESTORE,
        CMD_EMPTY_TRASH,
        CMD_COPY,
        CMD_CUT,
        CMD_PASTE,
        CMD_REFRESH,
        CMD_PROPERTIES,
        CMD_BACK,
        CMD_FORWARD,
        CMD_UP,
        CMD_SELECTALL,
        CMD_TOGGLEHIDDEN,
        CMD_TOGGLESIDEBAR,
        CMD_SORT_NAME,
        CMD_SORT_DATE,
        CMD_SORT_TYPE,
        CMD_SORT_SIZE,
        CMD_SETTINGS,
        CMD_TASKS,
        CMD_QUIT
    };

    struct Rect {
        int y = 0, x = 0, h = 0, w = 0;
        bool contains(int yy, int xx) const {
            return yy >= y && yy < y + h && xx >= x && xx < x + w;
        }
    };

    struct Btn {
        Rect r;
        int id = 0;
        bool enabled = true;
    };

    struct ViewState {
        fs::path current;
        std::vector<fs::path> history;
        int histPos = 0;
        std::set<std::string> selected;
        int cursor = 0;
        int scroll = 0;
        int anchor = 0;
        SortKey sortKey = SortKey::Name;
        bool sortAsc = true;
    };

    struct PaneList {
        const std::vector<Entry>* entries = nullptr;
        const std::set<std::string>* selected = nullptr;
        int cursor = 0;
        int scroll = 0;
        SortKey sortKey = SortKey::Name;
        bool sortAsc = true;
        bool loading = false;
        bool focused = true;
        bool hasSearch = false;
    };

    struct Columns {
        int nameX = 0, nameW = 0;
        int dateX = 0, dateW = 0;
        int typeX = 0, typeW = 0;
        int sizeX = 0, sizeW = 0;
    };

    enum class DropDir { Top, Bottom, Left, Right };

    struct PaneState {
        bool alive = true;
        ViewState view;
        std::vector<Entry> allEntries;
        std::vector<Entry> entries;
        bool loading = false;
        Rect rect;
        Rect closeRect;
    };

    struct PaneNode {
        int pane = -1;
        bool splitX = false;
        int ratio = 50;
        bool animating = false;
        int animFrom = 50;
        int animTo = 50;
        std::chrono::steady_clock::time_point animStart{};
        std::unique_ptr<PaneNode> first;
        std::unique_ptr<PaneNode> second;
        bool isLeaf() const { return pane >= 0; }
    };

    struct Workspace {
        std::unique_ptr<PaneNode> root;
        std::vector<PaneState> panes;
        int activePane = 0;
        int paneCount = 1;
    };

    struct TabState : ViewState {
        std::unique_ptr<Workspace> saved;
    };

    struct MenuItem {
        Cmd cmd = CMD_NONE;
        std::string label;
        bool enabled = true;
        bool sep = false;
    };

    struct Quick {
        std::string icon;
        std::string label;
        fs::path path;
    };

    fs::path startPath;
    Theme theme = Theme::Dark;
    bool highContrast = false;
    bool animations = true;
    fs::path current;
    fs::path trashFiles;
    fs::path trashInfo;
    std::vector<Entry> allEntries;
    std::vector<Entry> entries;
    std::vector<fs::path> history;
    int histPos = 0;
    std::set<std::string> selected;
    int cursor = 0;
    int scroll = 0;
    int anchor = 0;
    SortKey sortKey = SortKey::Name;
    bool sortAsc = true;
    bool showHidden = false;
    bool showSidebar = true;
    bool shouldQuit = false;
    std::vector<fs::path> clipboard;
    bool clipboardCut = false;
    std::string statusMessage;
    TaskManager taskManager;
    DirectoryLoader dirLoader;
    std::uint64_t dirGeneration = 0;
    bool dirLoading = false;
    PathCompleter pathCompleter;
    std::uint64_t pathCompletionGeneration = 0;
    std::string refreshKeepName;
    std::string refreshKeepAnchor;
    int refreshOldCursor = 0;
    std::string pendingSelectName;
    bool pendingRestoreOnFailure = false;
    bool dirRestoreOnFailure = false;
    fs::path dirPrevPath;
    std::vector<fs::path> dirPrevHistory;
    int dirPrevHistPos = 0;
    int dirPrevCursor = 0;
    int dirPrevScroll = 0;
    int dirPrevAnchor = 0;
    std::set<std::string> dirPrevSelected;
    int spinnerFrame = 0;
    std::set<int> notifiedTasks;
    uintmax_t freeBytes = 0;
    bool freeOk = false;
    chtype attrSel = A_REVERSE;
    chtype attrChrome = A_REVERSE;
    chtype attrHover = A_BOLD;
    chtype attrSelHover = A_REVERSE | A_BOLD;
    chtype attrCloseHover = A_REVERSE | A_BOLD;
    chtype attrTask = A_BOLD;
    chtype attrDrop = A_REVERSE;
    int mouseX = -1, mouseY = -1;
    bool mouseValid = false;

    std::vector<Quick> quickItems;

    std::string searchBuf;
    std::chrono::steady_clock::time_point searchTime;
    bool searchActive = false;
    std::string searchQuery;
    bool searchEditing = false;
    size_t searchCursor = 0;
    std::string pathInput;
    bool pathEditing = false;
    size_t pathCursor = 0;
    std::chrono::steady_clock::time_point lastClickTime;
    int lastClickX = -1, lastClickY = -1;
    std::chrono::steady_clock::time_point lastRightTime;

    bool scrollbarVisible = false;
    bool scrollbarHover = false;
    bool scrollbarDragging = false;
    bool leftButtonDown = false;
    bool skipDraw = false;
    int scrollbarDragOffset = 0;
    Rect scrollThumbRect, scrollTrackRect;

    int toolbarY = 0, addrY = 1, contentTop = 2, contentBottom = 0;
    int crumbAreaX = 13;
    int statusY = 0;
    int sidebarW = 0;
    double sidebarCurrent = -1.0;
    int sidebarFrom = 0, sidebarTo = 0;
    bool sidebarAnimating = false;
    std::chrono::steady_clock::time_point sidebarAnimStart;
    int listX = 0, listW = 0;
    int headerY = 0, rowsTop = 0, rowsBottom = 0, visibleRows = 0;
    Columns activeCols;
    Rect headerNameR, headerDateR, headerTypeR, headerSizeR;
    Rect taskButtonRect;
    Rect searchBoxRect;
    std::vector<Btn> toolbarButtons;
    std::vector<TabState> tabs;
    int activeTab = 0;
    std::vector<Btn> tabButtons;
    std::vector<Btn> tabCloseButtons;
    Rect newTabRect, minimizeAppRect, closeAppRect;
    std::vector<Rect> crumbRects;
    std::vector<fs::path> crumbPaths;
    std::vector<Rect> sidebarRects;
    std::vector<int> sidebarIndex;

    std::unique_ptr<PaneNode> paneRoot;
    std::vector<PaneState> panes;
    int activePane = 0;
    int paneCount = 1;
    bool splitShown = false;
    int tabDragId = -1;
    int tabDragStartX = -1, tabDragStartY = -1;
    bool tabDragMoved = false;
    int addrX = 0, addrW = 0;

    void initBaseState();
    void initState(const fs::path& start);
    void rebuildQuickItems();
    ViewState snapshotView() const;
    void loadViewState(const ViewState& v);
    void switchTab(int idx);
    void newTab();
    void closeTab(int idx);
    void clearPaneInput();
    void saveActivePane();
    void loadPaneIntoActive(int id);
    void activatePane(int id);
    void saveActiveTabWorkspace();
    void loadTabWorkspace(int idx);
    void openSplitFromTab(int tabId, int targetPane, DropDir dir);
    void closePane(int id);
    int paneAt(int x, int y) const;
    DropDir dropDirFor(const Rect& r, int x, int y) const;
    void remapPaneTree(PaneNode* n, int base);
    bool attachPaneTreeAt(PaneNode* n, int targetPane,
                          std::unique_ptr<PaneNode>& sub, DropDir dir);
    bool splitPaneLeaf(PaneNode* n, int target, int newId, DropDir dir);
    bool removePaneLeaf(std::unique_ptr<PaneNode>& n, int id, int& candidate);
    int firstLeafId(const PaneNode* n) const;
    void layoutPaneTree(PaneNode* n, int x, int y, int w, int h);
    PaneNode* findPaneLeaf(PaneNode* n, int pane) const;
    void startSplitAnim(PaneNode* node, bool newFirst);
    void stopAnimations();
    bool animationsRunning() const;
    Columns makeColumns(int listX, int listW) const;
    PaneList activePaneList();
    void computeLayout();
    int hoverSignature(int x, int y) const;
    bool mouseHover() const { return mouseValid && !scrollbarDragging; }
    int activeScrollbarX() const;
    void draw();
    void drawTabs();
    void drawAddress();
    void drawSearchBox();
    void drawSidebar();
    void drawList();
    void drawScrollbar();
    void drawPaneList(const PaneList& st, int headerY, int rowsTop, int rowsBottom,
                      int visibleRows, int listX, int listW, const Columns& cols,
                      bool recordHitRects);
    void drawPaneScrollbar(const PaneList& st, int rowsTop, int rowsBottom,
                           int visibleRows, int scrollX, bool interactive);
    void drawInactiveAddress(int x, int y, int w, const ViewState& st);
    void drawSplitClose();
    void drawDropPreview();
    void drawDragHint();
    void scrollToMouse(int y);
    void drawStatus();

    void refresh(bool fallbackToCwd = false);
    bool pollDirectory();
    void sortEntries();
    void applySearchFilter(bool selectFirst = false);
    void clearSearch();
    void updateSearchResults();
    void removeLastSearchChar();
    void deleteForwardSearchChar();
    void startPathEdit();
    void commitPathInput();
    void removeLastPathChar();
    void deleteForwardPathChar();
    void requestPathCompletion();
    void applyPathCompletion(const PathCompletionResult& result);
    bool pollPathCompletion();
    void applySort(SortKey k);
    void ensureVisible();
    void setStatus(const std::string& msg) { statusMessage = msg; }

    void navigate(const fs::path& p, bool addHistory = true);
    void goBack();
    void goForward();
    void goUp();

    void selectOnly(int idx);
    void expandTo(int idx);
    void toggleIdx(int idx);
    void selectAll();
    void moveCursor(int delta);
    std::string currentName() const;

    void openCurrent();
    void openExternal(const fs::path& p);

    bool inTrash() const;
    std::string displayName(const fs::path& p) const;
    std::string uniqueTrashName(const std::string& filename) const;
    void moveToTrash(const std::vector<fs::path>& items);
    void trashDeleteSelection(const std::vector<fs::path>& items);
    void restoreSelection();
    void emptyTrash();

    void copySel(bool cut);
    void paste();
    void deleteSelection();
    void newFolder();
    void renameCurrent();
    void showProperties();
    void showHelp();
    void showAbout();
    void applyTheme();
    void showSettings();
    bool saveSettings();
    bool saveSession(const fs::path& path);
    bool restoreSession(const fs::path& path);
    bool shelveSession();
    int chooseSession(const std::vector<ShelvedSession>& sessions);
    std::string themeLabel() const;
    int popupChoice(const std::vector<std::string>& options, int current,
                    int px, int py);
    void showTaskCenter();
    bool pollTasks();
    std::string taskLine(const TaskInfo& task) const;

    std::vector<fs::path> selectionPaths() const;
    std::string uniqueName(const fs::path& dir, const std::string& base) const;
    std::string uniqueCopyName(const fs::path& dir, const std::string& filename) const;

    void handleMouse();
    void doToolbar(int id);
    void executeCmd(Cmd cmd);
    void showActionMenu(int px = -1, int py = -1);
    bool processKey(int k);
    bool processChar(wint_t c);
    void typeSearch(wint_t c);

    int showDialog(const std::string& title, const std::vector<std::string>& lines,
                   const std::vector<std::string>& buttons, int defaultIdx);
    bool confirmDialog(const std::string& title, const std::string& message);
    void infoDialog(const std::string& title, const std::vector<std::string>& lines);
    void permissionDeniedDialog(const fs::path& p);
    bool inputDialog(const std::string& title, const std::string& label, std::string& value);
    Cmd popupMenu(const std::vector<MenuItem>& items, int px, int py);
};

std::string App::themeLabel() const {
    switch (theme) {
    case Theme::Light:
        return i18n::tr(i18n::Key::ThemeLight);
    case Theme::Classic:
        return i18n::tr(i18n::Key::ThemeClassic);
    case Theme::Dark:
    default:
        return i18n::tr(i18n::Key::ThemeDark);
    }
}

bool App::saveSettings() {
    if (writeConfig(configFilePath(), i18n::language(), theme, highContrast, animations))
        return true;
    setStatus(i18n::tr(i18n::Key::ConfigSaveFailed));
    return false;
}

void App::applyTheme() {
    if (!has_colors()) {
        attrSel = A_REVERSE;
        attrChrome = A_REVERSE;
        attrHover = A_BOLD;
        attrSelHover = A_REVERSE | A_BOLD;
        attrCloseHover = A_REVERSE | A_BOLD;
        attrTask = A_BOLD;
        attrDrop = A_REVERSE;
        if (highContrast) {
            attrSel |= A_BOLD;
            attrChrome |= A_BOLD;
            attrDrop |= A_BOLD;
        }
        return;
    }

    bool rich = COLORS >= 256;

    if (theme == Theme::Classic) {
        if (highContrast)
            assume_default_colors(rich ? 231 : COLOR_WHITE,
                                  rich ? 16 : COLOR_BLACK);
        else
            assume_default_colors(COLOR_WHITE, COLOR_BLACK);
        init_pair(1, COLOR_BLACK, COLOR_CYAN);
        init_pair(6, COLOR_WHITE, COLOR_BLUE);
        init_pair(7, COLOR_WHITE, COLOR_RED);
        attrSel = COLOR_PAIR(1);
        attrChrome = A_REVERSE;
        attrHover = A_BOLD;
        attrSelHover = A_REVERSE | A_BOLD;
        attrCloseHover = highContrast ? (COLOR_PAIR(7) | A_BOLD) : COLOR_PAIR(7);
        attrTask = A_BOLD;
        attrDrop = COLOR_PAIR(6);
        if (highContrast) {
            attrSel |= A_BOLD;
            attrChrome |= A_BOLD;
            attrHover = COLOR_PAIR(1) | A_BOLD;
            attrTask = COLOR_PAIR(1) | A_BOLD;
            attrDrop |= A_BOLD;
        }
        return;
    }

    bool reverseSelection = false;
    if (theme == Theme::Light) {
        assume_default_colors(COLOR_BLACK, rich ? 231 : COLOR_WHITE);
        if (highContrast) {
            if (rich) {
                init_pair(1, 231, 16);
                init_pair(2, 16, 231);
                init_pair(3, 16, 226);
                init_pair(4, 231, 21);
                init_pair(5, 231, 21);
                init_pair(6, 231, 21);
                init_pair(7, 231, 196);
            } else {
                init_pair(1, COLOR_WHITE, COLOR_BLACK);
                init_pair(2, COLOR_BLACK, COLOR_WHITE);
                init_pair(3, COLOR_BLACK, COLOR_YELLOW);
                init_pair(4, COLOR_WHITE, COLOR_BLUE);
                init_pair(5, COLOR_WHITE, COLOR_BLUE);
                init_pair(6, COLOR_WHITE, COLOR_BLUE);
                init_pair(7, COLOR_WHITE, COLOR_RED);
            }
        } else if (rich) {
            init_pair(1, 16, 231);
            init_pair(2, 236, 231);
            init_pair(3, 24, 231);
            init_pair(4, 16, 231);
            init_pair(5, 24, 231);
            init_pair(6, 16, 153);
            init_pair(7, 231, 160);
            reverseSelection = true;
        } else {
            init_pair(1, COLOR_BLACK, COLOR_WHITE);
            init_pair(2, COLOR_BLACK, COLOR_WHITE);
            init_pair(3, COLOR_BLUE, COLOR_WHITE);
            init_pair(4, COLOR_BLACK, COLOR_WHITE);
            init_pair(5, COLOR_BLUE, COLOR_WHITE);
            init_pair(6, COLOR_BLACK, COLOR_CYAN);
            init_pair(7, COLOR_WHITE, COLOR_RED);
            reverseSelection = true;
        }
    } else {
        if (highContrast)
            assume_default_colors(rich ? 231 : COLOR_WHITE,
                                  rich ? 16 : COLOR_BLACK);
        else
            assume_default_colors(rich ? 252 : COLOR_WHITE,
                                  rich ? 236 : COLOR_BLACK);
        if (highContrast) {
            if (rich) {
                init_pair(1, 16, 226);
                init_pair(2, 231, 16);
                init_pair(3, 16, 51);
                init_pair(4, 16, 231);
                init_pair(5, 16, 51);
                init_pair(6, 231, 21);
                init_pair(7, 231, 196);
            } else {
                init_pair(1, COLOR_BLACK, COLOR_YELLOW);
                init_pair(2, COLOR_WHITE, COLOR_BLACK);
                init_pair(3, COLOR_BLACK, COLOR_CYAN);
                init_pair(4, COLOR_BLACK, COLOR_WHITE);
                init_pair(5, COLOR_BLACK, COLOR_CYAN);
                init_pair(6, COLOR_WHITE, COLOR_BLUE);
                init_pair(7, COLOR_WHITE, COLOR_RED);
            }
        } else if (rich) {
            init_pair(1, 255, 239);
            init_pair(2, 252, 236);
            init_pair(3, 255, 237);
            init_pair(4, 255, 240);
            init_pair(5, 117, 236);
            init_pair(6, 255, 24);
            init_pair(7, 231, 160);
        } else {
            init_pair(1, COLOR_WHITE, COLOR_BLACK);
            init_pair(2, COLOR_WHITE, COLOR_BLACK);
            init_pair(3, COLOR_WHITE, COLOR_BLACK);
            init_pair(4, COLOR_WHITE, COLOR_BLUE);
            init_pair(5, COLOR_CYAN, COLOR_BLACK);
            init_pair(6, COLOR_WHITE, COLOR_BLUE);
            init_pair(7, COLOR_WHITE, COLOR_RED);
            reverseSelection = true;
        }
    }

    attrSel = COLOR_PAIR(1);
    attrChrome = COLOR_PAIR(2);
    attrHover = COLOR_PAIR(3);
    attrSelHover = COLOR_PAIR(4);
    attrTask = COLOR_PAIR(5) | A_BOLD;
    attrDrop = COLOR_PAIR(6);
    attrCloseHover = COLOR_PAIR(7);

    if (reverseSelection) {
        attrSel |= A_REVERSE | A_BOLD;
        attrSelHover |= A_REVERSE | A_BOLD;
        attrHover = A_REVERSE | A_BOLD;
    }
    if (highContrast) {
        attrSel |= A_BOLD;
        attrChrome |= A_BOLD;
        attrHover |= A_BOLD;
        attrSelHover |= A_BOLD;
        attrTask |= A_BOLD;
        attrDrop |= A_BOLD;
        attrCloseHover |= A_BOLD;
    }
}

bool App::saveSession(const fs::path& path) {
    if (tabs.empty() || activeTab < 0 || activeTab >= (int)tabs.size())
        return false;
    int savedActiveTab = activeTab;
    saveActiveTabWorkspace();
    auto fail = [&]() {
        loadTabWorkspace(savedActiveTab);
        return false;
    };

    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec)
        return fail();

    auto writeView = [](BinWriter& w, const ViewState& v) {
        w.path(v.current);
        w.u64((uint64_t)v.history.size());
        for (const fs::path& p : v.history)
            w.path(p);
        w.u32((uint32_t)v.histPos);
        w.u64((uint64_t)v.selected.size());
        for (const std::string& name : v.selected)
            w.str(name);
        w.u32((uint32_t)v.cursor);
        w.u32((uint32_t)v.scroll);
        w.u32((uint32_t)v.anchor);
        w.u32((uint32_t)v.sortKey);
        w.boolean(v.sortAsc);
    };

    std::function<void(BinWriter&, const PaneNode*)> writeNode =
        [&](BinWriter& w, const PaneNode* n) {
            w.boolean(n != nullptr);
            if (!n)
                return;
            w.u32(n->pane < 0 ? 0xffffffffu : (uint32_t)n->pane);
            w.boolean(n->splitX);
            w.u32((uint32_t)n->ratio);
            writeNode(w, n->first.get());
            writeNode(w, n->second.get());
        };

    auto writeEntryList = [&](BinWriter& w, const std::vector<Entry>& list) {
        w.u64((uint64_t)list.size());
        for (const Entry& e : list) {
            w.str(e.name);
            w.path(e.path);
            w.boolean(e.isDir);
            w.boolean(e.isLink);
            w.u64((uint64_t)e.size);
            w.u64((uint64_t)e.mtime);
            w.str(e.type);
        }
    };

    std::vector<TaskRecord> records = taskManager.exportRecords();
    std::size_t runningTasks = 0;
    for (const TaskRecord& rec : records) {
        if (rec.info.state == TaskState::Running)
            runningTasks++;
    }

    std::time_t now = std::time(nullptr);
    std::string location = plat::pathToUtf8(tabs[(std::size_t)savedActiveTab].current);
    if (location.empty())
        location = plat::pathToUtf8(current);

    fs::path tmp = path;
    tmp += ".tmp";
    {
        BinWriter w(tmp);
        w.str("TEXTSES1");
        w.u32(2);
        w.u64((uint64_t)now);
        w.str(location);
        w.u64((uint64_t)tabs.size());
        w.u64((uint64_t)runningTasks);

        w.boolean(showHidden);
        w.boolean(showSidebar);
        w.boolean(clipboardCut);
        w.u64((uint64_t)clipboard.size());
        for (const fs::path& p : clipboard)
            w.path(p);
        w.str(searchQuery);
        w.u32((uint32_t)savedActiveTab);

        w.u64((uint64_t)records.size());
        for (const TaskRecord& rec : records) {
            const TaskInfo& info = rec.info;
            w.u32((uint32_t)info.id);
            w.u32((uint32_t)info.kind);
            w.str(info.title);
            w.u32((uint32_t)info.state);
            w.u64((uint64_t)info.total);
            w.u64((uint64_t)info.done);
            w.u64((uint64_t)info.skipped);
            w.u64((uint64_t)info.failed);
            w.str(info.error);
            w.path(rec.statusPath);
        }

        w.u64((uint64_t)tabs.size());
        for (const TabState& tab : tabs) {
            writeView(w, static_cast<const ViewState&>(tab));
            w.boolean(tab.saved != nullptr);
            if (!tab.saved)
                continue;
            const Workspace& ws = *tab.saved;
            writeNode(w, ws.root.get());
            w.u64((uint64_t)ws.panes.size());
            for (const PaneState& ps : ws.panes) {
                w.boolean(ps.alive);
                writeView(w, ps.view);
                writeEntryList(w, ps.allEntries);
                writeEntryList(w, ps.entries);
            }
            w.u32((uint32_t)ws.activePane);
            w.u32((uint32_t)ws.paneCount);
        }
        if (!w.ok()) {
            std::error_code ignore;
            fs::remove(tmp, ignore);
            return fail();
        }
    }
    if (!replaceFileAtomic(tmp, path))
        return fail();
    return true;
}

bool App::restoreSession(const fs::path& path) {
    BinReader r(path);
    if (!r.ok())
        return false;
    std::string magic;
    uint32_t version = 0;
    uint64_t savedAt = 0, headerTabs = 0, headerRunning = 0;
    std::string location;
    if (!r.str(magic) || magic != "TEXTSES1" || !r.u32(version) || version != 2 ||
        !r.u64(savedAt) || !r.str(location) || !r.u64(headerTabs) ||
        !r.u64(headerRunning) || headerTabs == 0 || headerTabs > 10000 ||
        headerRunning > 100000)
        return false;
    (void)savedAt;

    bool newShowHidden = false, newShowSidebar = true, newClipboardCut = false;
    if (!r.boolean(newShowHidden) || !r.boolean(newShowSidebar) ||
        !r.boolean(newClipboardCut))
        return false;
    uint64_t clipboardCount = 0;
    if (!r.u64(clipboardCount) || clipboardCount > 100000)
        return false;
    std::vector<fs::path> newClipboard;
    newClipboard.reserve((std::size_t)clipboardCount);
    for (uint64_t i = 0; i < clipboardCount; ++i) {
        fs::path p;
        if (!r.path(p))
            return false;
        newClipboard.push_back(std::move(p));
    }
    std::string newSearchQuery;
    if (!r.str(newSearchQuery) || newSearchQuery.size() > 200000)
        return false;
    uint32_t newActiveTab = 0;
    if (!r.u32(newActiveTab))
        return false;

    uint64_t taskCount = 0;
    if (!r.u64(taskCount) || taskCount > 100000)
        return false;
    std::vector<TaskRecord> newTasks;
    newTasks.reserve((std::size_t)taskCount);
    for (uint64_t i = 0; i < taskCount; ++i) {
        uint32_t id = 0, kind = 0, state = 0;
        uint64_t total = 0, done = 0, skipped = 0, failed = 0;
        std::string title, error;
        fs::path statusPath;
        if (!r.u32(id) || !r.u32(kind) || kind > 4 || !r.str(title) ||
            !r.u32(state) || state > 2 || !r.u64(total) || !r.u64(done) ||
            !r.u64(skipped) || !r.u64(failed) || !r.str(error) ||
            !r.path(statusPath))
            return false;
        TaskRecord rec;
        rec.info.id = (int)id;
        rec.info.kind = (TaskKind)kind;
        rec.info.title = std::move(title);
        rec.info.state = (TaskState)state;
        rec.info.total = (std::size_t)total;
        rec.info.done = (std::size_t)done;
        rec.info.skipped = (std::size_t)skipped;
        rec.info.failed = (std::size_t)failed;
        rec.info.error = std::move(error);
        rec.statusPath = std::move(statusPath);
        newTasks.push_back(std::move(rec));
    }

    auto normalizeView = [](ViewState& v) {
        if (v.history.empty()) {
            v.history.push_back(v.current);
            v.histPos = 0;
        }
        v.histPos = std::clamp(v.histPos, 0, (int)v.history.size() - 1);
        v.cursor = std::max(0, v.cursor);
        v.scroll = std::max(0, v.scroll);
        v.anchor = std::max(0, v.anchor);
        int sk = (int)v.sortKey;
        if (sk < 0 || sk > 3)
            v.sortKey = SortKey::Name;
    };

    auto readView = [&](ViewState& v) -> bool {
        if (!r.path(v.current))
            return false;
        uint64_t histCount = 0;
        if (!r.u64(histCount) || histCount > 100000)
            return false;
        v.history.clear();
        v.history.reserve((std::size_t)histCount);
        for (uint64_t i = 0; i < histCount; ++i) {
            fs::path p;
            if (!r.path(p))
                return false;
            v.history.push_back(std::move(p));
        }
        uint32_t histPos = 0, cursor = 0, scroll = 0, anchor = 0, sortKey = 0;
        uint64_t selCount = 0;
        if (!r.u32(histPos))
            return false;
        if (!r.u64(selCount) || selCount > 100000)
            return false;
        v.selected.clear();
        for (uint64_t i = 0; i < selCount; ++i) {
            std::string name;
            if (!r.str(name))
                return false;
            v.selected.insert(std::move(name));
        }
        if (!r.u32(cursor) || !r.u32(scroll) || !r.u32(anchor) ||
            !r.u32(sortKey) || sortKey > 3 || !r.boolean(v.sortAsc))
            return false;
        v.histPos = (int)histPos;
        v.cursor = (int)cursor;
        v.scroll = (int)scroll;
        v.anchor = (int)anchor;
        v.sortKey = (SortKey)sortKey;
        normalizeView(v);
        return true;
    };

    std::function<bool(std::unique_ptr<PaneNode>&, int)> readNode =
        [&](std::unique_ptr<PaneNode>& node, int depth) -> bool {
            bool has = false;
            if (!r.boolean(has))
                return false;
            if (!has) {
                node.reset();
                return true;
            }
            if (depth > 128)
                return false;
            uint32_t pane = 0, ratio = 0;
            bool splitX = false;
            if (!r.u32(pane) || !r.boolean(splitX) || !r.u32(ratio))
                return false;
            node = std::make_unique<PaneNode>();
            node->pane = pane == 0xffffffffu ? -1 : (int)pane;
            node->splitX = splitX;
            node->ratio = (ratio > 0 && ratio < 100) ? (int)ratio : 50;
            if (!readNode(node->first, depth + 1) ||
                !readNode(node->second, depth + 1))
                return false;
            return true;
        };

    auto readEntryList = [&](std::vector<Entry>& list) -> bool {
        uint64_t count = 0;
        if (!r.u64(count) || count > 5000000)
            return false;
        list.clear();
        list.reserve((std::size_t)std::min<uint64_t>(count, 100000));
        for (uint64_t i = 0; i < count; ++i) {
            Entry e;
            uint64_t size = 0, mtime = 0;
            if (!r.str(e.name) || !r.path(e.path) || !r.boolean(e.isDir) ||
                !r.boolean(e.isLink) || !r.u64(size) || !r.u64(mtime) ||
                !r.str(e.type))
                return false;
            e.size = (uintmax_t)size;
            e.mtime = (std::time_t)mtime;
            list.push_back(std::move(e));
        }
        return true;
    };

    auto readWorkspace = [&](std::unique_ptr<Workspace>& out) -> bool {
        auto ws = std::make_unique<Workspace>();
        if (!readNode(ws->root, 0))
            return false;
        uint64_t paneCount = 0;
        if (!r.u64(paneCount) || paneCount == 0 || paneCount > 10000)
            return false;
        ws->panes.resize((std::size_t)paneCount);
        for (PaneState& ps : ws->panes) {
            if (!r.boolean(ps.alive) || !readView(ps.view) ||
                !readEntryList(ps.allEntries) || !readEntryList(ps.entries))
                return false;
            ps.loading = false;
        }
        uint32_t activePane = 0, storedCount = 0;
        if (!r.u32(activePane) || !r.u32(storedCount))
            return false;
        std::set<int> leaves;
        std::function<bool(const PaneNode*)> validateNode = [&](const PaneNode* n) -> bool {
            if (!n)
                return false;
            if (n->isLeaf()) {
                if (n->first || n->second)
                    return false;
                int id = n->pane;
                if (id < 0 || id >= (int)ws->panes.size() || !ws->panes[(std::size_t)id].alive)
                    return false;
                if (!leaves.insert(id).second)
                    return false;
                return true;
            }
            if (n->pane != -1 || !n->first || !n->second)
                return false;
            return validateNode(n->first.get()) && validateNode(n->second.get());
        };
        if (!ws->root || !validateNode(ws->root.get()) || leaves.empty())
            return false;
        for (std::size_t i = 0; i < ws->panes.size(); ++i) {
            if (ws->panes[i].alive != (leaves.count((int)i) > 0))
                return false;
        }
        ws->activePane = (int)activePane;
        if (ws->activePane < 0 || ws->activePane >= (int)ws->panes.size() ||
            !ws->panes[(std::size_t)ws->activePane].alive)
            ws->activePane = *leaves.begin();
        ws->paneCount = (int)leaves.size();
        out = std::move(ws);
        return true;
    };

    uint64_t tabCount = 0;
    if (!r.u64(tabCount) || tabCount != headerTabs || tabCount == 0 ||
        tabCount > 10000)
        return false;
    std::vector<TabState> newTabs;
    newTabs.reserve((std::size_t)tabCount);
    for (uint64_t i = 0; i < tabCount; ++i) {
        TabState tab;
        if (!readView(static_cast<ViewState&>(tab)))
            return false;
        bool hasSaved = false;
        if (!r.boolean(hasSaved))
            return false;
        if (hasSaved && !readWorkspace(tab.saved))
            return false;
        newTabs.push_back(std::move(tab));
    }
    if (!r.ok() || (std::size_t)newActiveTab >= newTabs.size())
        return false;

    tabs = std::move(newTabs);
    showHidden = newShowHidden;
    showSidebar = newShowSidebar;
    clipboard = std::move(newClipboard);
    clipboardCut = newClipboardCut;
    taskManager.importRecords(newTasks);
    notifiedTasks.clear();
    for (const TaskRecord& rec : newTasks) {
        if (rec.info.state != TaskState::Running)
            notifiedTasks.insert(rec.info.id);
    }
    activeTab = -1;
    loadTabWorkspace((int)newActiveTab);
    searchQuery = newSearchQuery;
    searchCursor = searchQuery.size();
    searchEditing = false;
    searchActive = false;
    searchBuf.clear();
    pathEditing = false;
    pathInput.clear();
    pathCursor = 0;
    pendingSelectName.clear();
    setStatus(i18n::tr(i18n::Key::SessionRestored));
    std::error_code ec;
    fs::remove(path, ec);
    return true;
}

bool App::shelveSession() {
    if (tabs.empty())
        return false;
    std::error_code ec;
    fs::create_directories(sessionsDirPath(), ec);
    if (ec) {
        infoDialog(i18n::tr(i18n::Key::SessionChooserTitle),
                   {i18n::tr(i18n::Key::SessionShelveFailed)});
        return false;
    }
    fs::path file = uniqueStateFile(sessionsDirPath(), "session", 0, ".session");
    if (!saveSession(file)) {
        infoDialog(i18n::tr(i18n::Key::SessionChooserTitle),
                   {i18n::tr(i18n::Key::SessionShelveFailed)});
        return false;
    }
    taskManager.setKeepRunningOnExit(true);
    shouldQuit = true;
    return true;
}

int App::chooseSession(const std::vector<ShelvedSession>& sessions) {
    if (sessions.empty())
        return -1;
    if (COLS < 40 || LINES < 8)
        return -1;

    int w = std::min(COLS - 4, 76);
    int listRows = std::min((int)sessions.size(), 8);
    int h = std::min(LINES - 2, std::max(8, listRows + 5));
    int listH = std::max(1, h - 5);
    int y = (LINES - h) / 2;
    int x = (COLS - w) / 2;
    WINDOW* win = newwin(h, w, y, x);
    if (!win)
        return -1;
    keypad(win, TRUE);
    WindowAnimator fx(win, y, x, w, h, animations);
    wtimeout(win, -1);

    std::string resumeLabel = i18n::tr(i18n::Key::ResumeSession);
    std::string newLabel = i18n::tr(i18n::Key::NewSession);
    int bw1 = dlgButtonW(resumeLabel);
    int bw2 = dlgButtonW(newLabel);
    int gap = 2;
    int bx1 = std::max(2, (w - (bw1 + bw2 + gap)) / 2);
    int bx2 = bx1 + bw1 + gap;
    int by = h - 2;

    int selected = 0;
    int scroll = 0;
    int buttonFocus = -1;
    int mouseY = -1, mouseX = -1;
    bool mouseValid = false;
    int result = -1;
    bool close = false;

    auto clampView = [&]() {
        scroll = std::clamp(scroll, 0, std::max(0, (int)sessions.size() - listH));
        if (selected < scroll)
            scroll = selected;
        if (selected >= scroll + listH)
            scroll = selected - listH + 1;
        scroll = std::clamp(scroll, 0, std::max(0, (int)sessions.size() - listH));
    };

    while (result < 0 && !close) {
        clampView();
        werase(win);
        box(win, 0, 0);
        wput(win, 0, 2, std::max(0, w - 4),
             " " + i18n::tr(i18n::Key::SessionChooserTitle) + " ", A_BOLD);
        wput(win, 1, 2, std::max(0, w - 4),
             i18n::tr(i18n::Key::SessionChooserPrompt), A_NORMAL);

        int hoverRow = -1;
        int hoverBtn = -1;
        if (mouseValid) {
            if (mouseY >= 2 && mouseY < 2 + listH && mouseX >= 1 && mouseX < w - 1) {
                int idx = scroll + (mouseY - 2);
                if (idx >= 0 && idx < (int)sessions.size())
                    hoverRow = idx;
            }
            if (mouseY == by) {
                if (mouseX >= bx1 && mouseX < bx1 + bw1)
                    hoverBtn = 0;
                else if (mouseX >= bx2 && mouseX < bx2 + bw2)
                    hoverBtn = 1;
            }
        }

        for (int row = 0; row < listH; ++row) {
            int idx = scroll + row;
            if (idx >= (int)sessions.size())
                break;
            const ShelvedSession& s = sessions[(std::size_t)idx];
            std::tm tm{};
            char timeBuf[64] = "";
            if (plat::localTime(s.savedAt, tm))
                std::strftime(timeBuf, sizeof(timeBuf), "%Y-%m-%d %H:%M", &tm);
            std::string meta = timeBuf;
            if (!meta.empty())
                meta += "  ";
            meta += sanitize(s.location);
            meta += "  (";
            meta += i18n::tf(i18n::Key::SessionTabCount, s.tabCount);
            if (s.runningTasks > 0) {
                meta += ", ";
                meta += i18n::tf(i18n::Key::SessionTaskCount, s.runningTasks);
            }
            meta += ")";

            chtype attr = A_NORMAL;
            if (idx == selected)
                attr = (hoverRow == idx ? attrSelHover : attrSel) | A_BOLD;
            else if (hoverRow == idx)
                attr = attrHover | A_BOLD;
            if (idx == selected || hoverRow == idx)
                wput(win, 2 + row, 1, w - 2, "", attr);
            wput(win, 2 + row, 1, w - 2, "  " + meta, attr);
        }
        if (scroll > 0)
            mvwaddch(win, 2, w - 2, ACS_UARROW);
        if (scroll + listH < (int)sessions.size())
            mvwaddch(win, 2 + listH - 1, w - 2, ACS_DARROW);
        wput(win, h - 3, 2, std::max(0, w - 4),
             i18n::tr(i18n::Key::SessionChooserHint), A_DIM);

        drawDlgButton(win, by, bx1, resumeLabel, true,
                      hoverBtn == 0 || buttonFocus == 0, attrHover, attrSelHover);
        drawDlgButton(win, by, bx2, newLabel, false,
                      hoverBtn == 1 || buttonFocus == 1, attrHover, attrSelHover);
        fx.present();

        wint_t wc = 0;
        int r = wget_wch(win, &wc);
        if (r == ERR)
            break;
        if (r == KEY_CODE_YES) {
            if (wc == KEY_MOUSE) {
                MEVENT ev;
                if (getmouse(&ev) == OK) {
                    if (ev.bstate & REPORT_MOUSE_POSITION) {
                        mouseValid = true;
                        mouseY = ev.y - y;
                        mouseX = ev.x - x;
                    } else if (ev.bstate &
                               (BUTTON1_PRESSED | BUTTON1_CLICKED |
                                BUTTON1_DOUBLE_CLICKED)) {
                        int ly = ev.y - y;
                        int lx = ev.x - x;
                        bool doubled = (ev.bstate & BUTTON1_DOUBLE_CLICKED) != 0;
                        if (ly >= 2 && ly < 2 + listH && lx >= 1 && lx < w - 1) {
                            int idx = scroll + (ly - 2);
                            if (idx >= 0 && idx < (int)sessions.size()) {
                                selected = idx;
                                buttonFocus = -1;
                                if (doubled)
                                    result = selected;
                            }
                        } else if (ly == by && lx >= bx1 && lx < bx1 + bw1) {
                            result = selected;
                        } else if (ly == by && lx >= bx2 && lx < bx2 + bw2) {
                            close = true;
                        } else {
                            close = true;
                        }
                    }
                }
            } else if (wc == KEY_UP) {
                selected = (selected - 1 + (int)sessions.size()) % (int)sessions.size();
                buttonFocus = -1;
            } else if (wc == KEY_DOWN) {
                selected = (selected + 1) % (int)sessions.size();
                buttonFocus = -1;
            } else if (wc == KEY_HOME) {
                selected = 0;
                buttonFocus = -1;
            } else if (wc == KEY_END) {
                selected = (int)sessions.size() - 1;
                buttonFocus = -1;
            } else if (wc == KEY_LEFT || wc == KEY_RIGHT) {
                if (buttonFocus >= 0)
                    buttonFocus = buttonFocus == 0 ? 1 : 0;
            } else if (wc == KEY_BTAB) {
                if (buttonFocus > 0)
                    buttonFocus--;
                else if (buttonFocus == 0)
                    buttonFocus = -1;
                else
                    buttonFocus = 1;
            } else if (wc == KEY_ENTER) {
                if (buttonFocus == 1) {
                    close = true;
                } else if (buttonFocus == 0) {
                    result = selected;
                } else {
                    result = selected;
                }
            } else if (wc == KEY_RESIZE) {
                close = true;
            }
        } else {
            if (wc == 27) {
                close = true;
            } else if (wc == '\t') {
                if (buttonFocus < 0)
                    buttonFocus = 0;
                else if (buttonFocus == 0)
                    buttonFocus = 1;
                else
                    buttonFocus = -1;
            } else if (wc == '\n' || wc == '\r') {
                if (buttonFocus == 1) {
                    close = true;
                } else if (buttonFocus == 0) {
                    result = selected;
                } else {
                    result = selected;
                }
            } else if (wc == 'n' || wc == 'N') {
                close = true;
            }
        }
    }
    fx.close();
    delwin(win);
    return result;
}

void App::run() {
    initscr();
    raw();
    noecho();
    keypad(stdscr, TRUE);
    curs_set(0);
#ifdef NCURSES_VERSION
    set_escdelay(25);
#endif
    if (has_colors()) {
        start_color();
        use_default_colors();
    }
    applyTheme();
    mousemask(ALL_MOUSE_EVENTS | REPORT_MOUSE_POSITION, nullptr);
    mouseinterval(0);
    enableMouseMotion();
    timeout(100);

    initBaseState();
    std::vector<ShelvedSession> shelved = listShelvedSessions();
    int choice = shelved.empty() ? -1 : chooseSession(shelved);
    bool attemptedRestore = choice >= 0 && choice < (int)shelved.size();
    bool restored = attemptedRestore &&
                    restoreSession(shelved[(std::size_t)choice].file);
    if (!restored) {
        initState(startPath);
        TabState firstTab;
        static_cast<ViewState&>(firstTab) = snapshotView();
        tabs.push_back(std::move(firstTab));
        activeTab = 0;
        if (attemptedRestore) {
            infoDialog(i18n::tr(i18n::Key::SessionChooserTitle),
                       {i18n::tr(i18n::Key::SessionRestoreFailed)});
        }
    }
    draw();

    bool running = true;
    while (running) {
        timeout(animationsRunning() ? 16 : 100);
        wint_t wc = 0;
        int r = get_wch(&wc);
        if (r == ERR) {
            bool dirty = animationsRunning();
            if (pollTasks())
                dirty = true;
            if (pollDirectory())
                dirty = true;
            if (pollPathCompletion())
                dirty = true;
            if (dirty)
                draw();
            continue;
        }
        bool quit = false;
        if (r == KEY_CODE_YES)
            quit = processKey((int)wc);
        else
            quit = processChar(wc);
        if (quit || shouldQuit) {
            running = false;
        } else {
            bool dirty = pollTasks();
            if (pollDirectory())
                dirty = true;
            if (pollPathCompletion())
                dirty = true;
            if (!skipDraw || dirty)
                draw();
        }
        skipDraw = false;
    }
    disableMouseMotion();
    endwin();
}

void App::initState(const fs::path& start) {
    std::error_code ec;
    fs::path p = fs::absolute(start, ec);
    if (ec) {
        ec.clear();
        p = start;
    }
    current = p;
    history.clear();
    history.push_back(current);
    histPos = 0;
    allEntries.clear();
    entries.clear();
    cursor = 0;
    scroll = 0;
    anchor = 0;
    selected.clear();
    searchQuery.clear();
    searchEditing = false;
    searchCursor = 0;
    searchActive = false;
    searchBuf.clear();

    panes.clear();
    panes.emplace_back();
    panes[0].view = snapshotView();
    paneRoot = std::make_unique<PaneNode>();
    paneRoot->pane = 0;
    activePane = 0;
    paneCount = 1;
    splitShown = false;

    initBaseState();
    refresh(true);
}

void App::initBaseState() {
    fs::path trashBase = plat::trashBaseDir();
    trashFiles = trashBase / "files";
    trashInfo = trashBase / "info";
    std::error_code tec;
    fs::create_directories(trashFiles, tec);
    tec.clear();
    fs::create_directories(trashInfo, tec);
    rebuildQuickItems();
}

void App::rebuildQuickItems() {
    quickItems.clear();
    for (const auto& loc : plat::userLocations())
        quickItems.push_back({loc.icon, loc.label, normPath(loc.path)});
    for (const auto& loc : plat::rootLocations())
        quickItems.push_back({loc.icon, loc.label, normPath(loc.path)});
    quickItems.push_back({ICON_TRASH, i18n::tr(i18n::Key::Trash), normPath(trashFiles)});
}

App::Columns App::makeColumns(int listX, int listW) const {
    Columns c;
    int wSize = listW >= 34 ? 10 : 0;
    int wDate = listW >= 50 ? 17 : 0;
    int wType = listW >= 64 ? 22 : 0;
    while (wSize + wDate + wType > listW - 12) {
        if (wType)
            wType = 0;
        else if (wDate)
            wDate = 0;
        else if (wSize)
            wSize = 0;
        else
            break;
    }
    int nameW = listW - wSize - wDate - wType;
    if (nameW < 0)
        nameW = 0;
    c.nameX = listX;
    c.nameW = nameW;
    c.dateX = c.nameX + nameW;
    c.dateW = wDate;
    c.typeX = c.dateX + wDate;
    c.typeW = wType;
    c.sizeX = c.typeX + wType;
    c.sizeW = wSize;
    return c;
}

App::PaneNode* App::findPaneLeaf(PaneNode* n, int pane) const {
    if (!n)
        return nullptr;
    if (n->isLeaf())
        return n->pane == pane ? n : nullptr;
    if (PaneNode* found = findPaneLeaf(n->first.get(), pane))
        return found;
    return findPaneLeaf(n->second.get(), pane);
}

void App::startSplitAnim(PaneNode* node, bool newFirst) {
    if (!node || node->isLeaf())
        return;
    if (!animations) {
        node->animating = false;
        return;
    }
    node->animFrom = newFirst ? 8 : 92;
    node->animTo = node->ratio;
    node->animStart = std::chrono::steady_clock::now();
    node->animating = true;
}

void App::stopAnimations() {
    sidebarAnimating = false;
    auto clearTree = [](auto&& self, PaneNode* n) -> void {
        if (!n)
            return;
        n->animating = false;
        if (!n->isLeaf()) {
            self(self, n->first.get());
            self(self, n->second.get());
        }
    };
    clearTree(clearTree, paneRoot.get());
    for (TabState& tab : tabs) {
        if (tab.saved)
            clearTree(clearTree, tab.saved->root.get());
    }
}

bool App::animationsRunning() const {
    if (!animations)
        return false;
    if (sidebarAnimating)
        return true;
    auto splitActive = [](auto&& self, const PaneNode* n) -> bool {
        if (!n)
            return false;
        if (!n->isLeaf() && n->animating)
            return true;
        return self(self, n->first.get()) || self(self, n->second.get());
    };
    return splitActive(splitActive, paneRoot.get());
}

void App::layoutPaneTree(PaneNode* n, int x, int y, int w, int h) {
    if (!n)
        return;
    if (n->isLeaf()) {
        if (n->pane < 0 || n->pane >= (int)panes.size())
            return;
        PaneState& p = panes[n->pane];
        p.rect = Rect{y, x, h, w};
        if (n->pane != 0 && w > 0 && h > 0) {
            int cw = std::min(3, w);
            p.closeRect = Rect{y, x + w - cw, 1, cw};
        } else {
            p.closeRect = Rect{};
        }
        return;
    }
    double ratioPct = n->ratio;
    if (n->animating) {
        double elapsed = (double)std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now() - n->animStart)
                             .count() /
                         1000.0;
        double t = std::clamp(elapsed / kFxDurationMs, 0.0, 1.0);
        double eased = t * t * (3.0 - 2.0 * t);
        ratioPct = n->animFrom + (n->animTo - n->animFrom) * eased;
        if (t >= 1.0)
            n->animating = false;
    }
    if (n->splitX) {
        int w1 = w > 1 ? std::clamp((int)std::lround(w * ratioPct / 100.0), 1, w - 1) : w;
        layoutPaneTree(n->first.get(), x, y, w1, h);
        layoutPaneTree(n->second.get(), x + w1, y, std::max(0, w - w1), h);
    } else {
        int h1 = h > 1 ? std::clamp((int)std::lround(h * ratioPct / 100.0), 1, h - 1) : h;
        layoutPaneTree(n->first.get(), x, y, w, h1);
        layoutPaneTree(n->second.get(), x, y + h1, w, std::max(0, h - h1));
    }
}

int App::paneAt(int x, int y) const {
    for (int i = 0; i < (int)panes.size(); ++i) {
        if (panes[i].alive && panes[i].rect.h > 0 && panes[i].rect.w > 0 &&
            panes[i].rect.contains(y, x))
            return i;
    }
    return -1;
}

App::DropDir App::dropDirFor(const Rect& r, int x, int y) const {
    double halfW = std::max(1.0, r.w / 2.0);
    double halfH = std::max(1.0, r.h / 2.0);
    double nx = (x - (r.x + r.w / 2.0)) / halfW;
    double ny = (y - (r.y + r.h / 2.0)) / halfH;
    if (std::abs(nx) < 0.25 && std::abs(ny) < 0.25)
        return DropDir::Bottom;
    if (std::abs(nx) >= std::abs(ny))
        return nx < 0 ? DropDir::Left : DropDir::Right;
    return ny < 0 ? DropDir::Top : DropDir::Bottom;
}

int App::activeScrollbarX() const {
    return listX + std::max(0, listW - 2);
}

void App::computeLayout() {
    int W = COLS;
    int H = LINES;
    toolbarY = 0;
    statusY = H - 1;
    contentTop = 2;
    contentBottom = H - 2;
    splitShown = paneCount > 1 && paneRoot != nullptr;

    int paneTop = 1;
    int paneH = std::max(0, contentBottom - paneTop + 1);
    if (paneRoot)
        layoutPaneTree(paneRoot.get(), 0, paneTop, W, paneH);

    Rect ar{1, 0, paneH, W};
    if (activePane >= 0 && activePane < (int)panes.size() &&
        panes[activePane].alive && panes[activePane].rect.h > 0)
        ar = panes[activePane].rect;

    int sidebarTarget = (!splitShown && showSidebar && W >= 72) ? 26 : 0;
    if (sidebarCurrent < 0.0) {
        sidebarCurrent = sidebarTarget;
        sidebarFrom = sidebarTarget;
        sidebarTo = sidebarTarget;
    } else if (!animations) {
        sidebarAnimating = false;
        sidebarCurrent = sidebarTarget;
        sidebarFrom = sidebarTarget;
        sidebarTo = sidebarTarget;
    } else if (sidebarAnimating) {
        double elapsed = (double)std::chrono::duration_cast<std::chrono::microseconds>(
                             std::chrono::steady_clock::now() - sidebarAnimStart)
                             .count() /
                         1000.0;
        double t = std::clamp(elapsed / kFxDurationMs, 0.0, 1.0);
        double eased = t * t * (3.0 - 2.0 * t);
        sidebarCurrent = sidebarFrom + (sidebarTo - sidebarFrom) * eased;
        if (t >= 1.0) {
            sidebarCurrent = sidebarTo;
            sidebarAnimating = false;
        }
    }
    if (animations && !sidebarAnimating &&
        std::lround(sidebarCurrent) != sidebarTarget) {
        sidebarFrom = (int)std::lround(sidebarCurrent);
        sidebarTo = sidebarTarget;
        sidebarAnimStart = std::chrono::steady_clock::now();
        sidebarAnimating = true;
        sidebarCurrent = sidebarFrom;
    } else if (animations && sidebarAnimating && sidebarTo != sidebarTarget) {
        sidebarFrom = (int)std::lround(sidebarCurrent);
        sidebarTo = sidebarTarget;
        sidebarAnimStart = std::chrono::steady_clock::now();
        sidebarAnimating = true;
        sidebarCurrent = sidebarFrom;
    } else if (!sidebarAnimating) {
        sidebarCurrent = sidebarTarget;
    }
    sidebarW = std::clamp((int)std::lround(sidebarCurrent), 0, W);
    addrX = ar.x;
    addrY = ar.y;
    headerY = ar.y + 1;
    rowsTop = ar.y + 2;
    rowsBottom = ar.y + std::max(0, ar.h - 1);
    visibleRows = std::max(0, rowsBottom - rowsTop + 1);
    addrW = std::max(0, ar.w - (activePane != 0 ? 3 : 0));

    listX = sidebarW ? sidebarW + 1 : ar.x;
    listW = sidebarW ? W - listX : ar.w;
    activeCols = makeColumns(listX, listW);
    headerNameR = Rect{headerY, activeCols.nameX, 1, activeCols.nameW};
    headerDateR = Rect{headerY, activeCols.dateX, 1, activeCols.dateW};
    headerTypeR = Rect{headerY, activeCols.typeX, 1, activeCols.typeW};
    headerSizeR = Rect{headerY, activeCols.sizeX, 1, activeCols.sizeW};

    searchBoxRect = Rect{};
    if (addrW >= 40) {
        int sw = std::clamp(addrW / 5, 10, 24);
        int maxSw = addrW - 13 - 1 - 8;
        if (maxSw >= 8) {
            sw = std::min(sw, maxSw);
            searchBoxRect = Rect{addrY, addrX + addrW - 1 - sw, 1, sw};
        }
    }

    int taskW = utf8Cols(i18n::tr(i18n::Key::TaskCenter)) + 4;
    taskW = std::max(0, std::min(taskW, COLS - 4));
    taskButtonRect = Rect{statusY, 0, 1, taskW};
}

int App::hoverSignature(int x, int y) const {
    if (minimizeAppRect.contains(y, x))
        return 2;
    if (closeAppRect.contains(y, x))
        return 1;
    for (int id = 1; id < (int)panes.size(); ++id) {
        if (panes[id].alive && panes[id].closeRect.w > 0 &&
            panes[id].closeRect.contains(y, x))
            return 95000 + id;
    }
    if (taskButtonRect.contains(y, x))
        return 90000;
    if (y == toolbarY) {
        for (const auto& b : tabCloseButtons)
            if (b.r.contains(y, x))
                return 10000 + b.id;
        for (const auto& b : tabButtons)
            if (b.r.contains(y, x))
                return 20000 + b.id;
        if (newTabRect.contains(y, x))
            return 3;
        return 0;
    }
    if (y == addrY) {
        for (const auto& b : toolbarButtons)
            if (b.enabled && b.r.contains(y, x))
                return 30000 + b.id;
        if (searchBoxRect.w > 0 && searchBoxRect.contains(y, x))
            return 45000;
        for (size_t i = 0; i < crumbRects.size(); ++i)
            if (crumbRects[i].contains(y, x))
                return 40000 + (int)i;
        return 0;
    }
    if (y == headerY) {
        if (headerNameR.contains(y, x))
            return 50001;
        if (headerDateR.contains(y, x))
            return 50002;
        if (headerTypeR.contains(y, x))
            return 50003;
        if (headerSizeR.contains(y, x))
            return 50004;
        return 0;
    }
    for (size_t i = 0; i < sidebarRects.size(); ++i)
        if (sidebarRects[i].contains(y, x))
            return 80000 + (int)i;
    if (y >= rowsTop && y <= rowsBottom &&
        x >= listX && x < listX + listW) {
        if (scrollbarVisible && x >= activeScrollbarX())
            return 60000;
        int idx = scroll + (y - rowsTop);
        if (idx >= 0 && idx < (int)entries.size())
            return 70000 + idx;
    }
    return 0;
}

void App::draw() {
    computeLayout();
    erase();

    if (COLS < 40 || LINES < 10) {
        std::string m = i18n::tr(i18n::Key::TerminalTooSmall);
        wput(stdscr, LINES / 2, 0, COLS, centerCols(m, COLS), A_BOLD);
        wrefresh(stdscr);
        return;
    }

    drawTabs();
    if (!splitShown) {
        drawAddress();
        drawSidebar();
        drawList();
        drawScrollbar();
    } else {
        sidebarRects.clear();
        sidebarIndex.clear();
        for (int id = 0; id < (int)panes.size(); ++id) {
            if (!panes[id].alive || id == activePane)
                continue;
            Rect r = panes[id].rect;
            if (r.w <= 0 || r.h <= 0)
                continue;
            const ViewState& ts = panes[id].view;
            int aw = std::max(0, r.w - (id != 0 ? 3 : 0));
            drawInactiveAddress(r.x, r.y, aw, ts);
            PaneList st;
            st.entries = &panes[id].entries;
            st.selected = &ts.selected;
            st.cursor = ts.cursor;
            st.scroll = ts.scroll;
            st.sortKey = ts.sortKey;
            st.sortAsc = ts.sortAsc;
            st.loading = panes[id].loading;
            st.focused = false;
            st.hasSearch = false;
            int hY = r.y + 1;
            int rTop = r.y + 2;
            int rBot = r.y + std::max(0, r.h - 1);
            int vis = std::max(0, rBot - rTop + 1);
            Columns cols = makeColumns(r.x, r.w);
            drawPaneList(st, hY, rTop, rBot, vis, r.x, r.w, cols, false);
            drawPaneScrollbar(st, rTop, rBot, vis,
                              r.x + std::max(0, r.w - 1), false);
        }
        drawAddress();
        drawList();
        drawScrollbar();
    }
    drawSplitClose();
    drawDropPreview();
    drawStatus();
    drawDragHint();

    wrefresh(stdscr);
}

App::ViewState App::snapshotView() const {
    ViewState v;
    v.current = current;
    v.history = history;
    v.histPos = histPos;
    v.selected = selected;
    v.cursor = cursor;
    v.scroll = scroll;
    v.anchor = anchor;
    v.sortKey = sortKey;
    v.sortAsc = sortAsc;
    return v;
}

void App::loadViewState(const ViewState& v) {
    current = v.current;
    history = v.history;
    histPos = v.histPos;
    selected = v.selected;
    cursor = v.cursor;
    scroll = v.scroll;
    anchor = v.anchor;
    sortKey = v.sortKey;
    sortAsc = v.sortAsc;
}

void App::clearPaneInput() {
    pendingSelectName.clear();
    searchQuery.clear();
    searchEditing = false;
    searchCursor = 0;
    searchActive = false;
    searchBuf.clear();
    pathEditing = false;
    pathInput.clear();
    pathCursor = 0;
    statusMessage.clear();
}

void App::saveActivePane() {
    if (activePane < 0 || activePane >= (int)panes.size() ||
        !panes[activePane].alive)
        return;
    PaneState& p = panes[activePane];
    p.view = snapshotView();
    p.allEntries = allEntries;
    p.entries = entries;
    p.loading = dirLoading;
    if (activePane == 0 && activeTab >= 0 && activeTab < (int)tabs.size())
        static_cast<ViewState&>(tabs[activeTab]) = p.view;
}

void App::loadPaneIntoActive(int id) {
    if (id < 0 || id >= (int)panes.size() || !panes[id].alive)
        return;
    PaneState& p = panes[id];
    loadViewState(p.view);
    allEntries = p.allEntries;
    entries = p.entries;
    dirLoading = false;
    clearPaneInput();
    refresh();
}

void App::activatePane(int id) {
    if (id == activePane || id < 0 || id >= (int)panes.size() ||
        !panes[id].alive)
        return;
    int oldPane = activePane;
    saveActivePane();
    if (oldPane >= 0 && oldPane < (int)panes.size())
        panes[oldPane].loading = false;
    activePane = id;
    loadPaneIntoActive(id);
}

void App::saveActiveTabWorkspace() {
    if (activeTab < 0 || activeTab >= (int)tabs.size())
        return;
    saveActivePane();
    if (activePane >= 0 && activePane < (int)panes.size())
        panes[activePane].loading = false;
    auto ws = std::make_unique<Workspace>();
    ws->root = std::move(paneRoot);
    ws->panes = std::move(panes);
    ws->activePane = activePane;
    ws->paneCount = paneCount;
    if (!ws->panes.empty())
        static_cast<ViewState&>(tabs[activeTab]) = ws->panes[0].view;
    tabs[activeTab].saved = std::move(ws);
}

void App::loadTabWorkspace(int idx) {
    if (idx < 0 || idx >= (int)tabs.size())
        return;
    activeTab = idx;
    TabState& t = tabs[idx];
    if (t.saved && t.saved->root) {
        paneRoot = std::move(t.saved->root);
        panes = std::move(t.saved->panes);
        activePane = t.saved->activePane;
        paneCount = std::max(1, t.saved->paneCount);
        t.saved.reset();
        if (activePane < 0 || activePane >= (int)panes.size() ||
            !panes[activePane].alive) {
            int leaf = firstLeafId(paneRoot.get());
            activePane = leaf >= 0 ? leaf : 0;
        }
    } else {
        paneRoot = std::make_unique<PaneNode>();
        paneRoot->pane = 0;
        panes.clear();
        panes.emplace_back();
        panes[0].view = static_cast<const ViewState&>(t);
        activePane = 0;
        paneCount = 1;
    }
    loadPaneIntoActive(activePane);
}

int App::firstLeafId(const PaneNode* n) const {
    if (!n)
        return -1;
    if (n->isLeaf())
        return n->pane;
    int id = firstLeafId(n->first.get());
    if (id >= 0)
        return id;
    return firstLeafId(n->second.get());
}

void App::remapPaneTree(PaneNode* n, int base) {
    if (!n)
        return;
    if (n->isLeaf()) {
        n->pane += base;
        return;
    }
    remapPaneTree(n->first.get(), base);
    remapPaneTree(n->second.get(), base);
}

bool App::attachPaneTreeAt(PaneNode* n, int targetPane,
                           std::unique_ptr<PaneNode>& sub, DropDir dir) {
    if (!n || !sub)
        return false;
    if (n->isLeaf()) {
        if (n->pane != targetPane)
            return false;
        auto oldLeaf = std::make_unique<PaneNode>();
        oldLeaf->pane = n->pane;
        n->pane = -1;
        n->splitX = (dir == DropDir::Left || dir == DropDir::Right);
        n->ratio = 50;
        if (dir == DropDir::Left || dir == DropDir::Top) {
            n->first = std::move(sub);
            n->second = std::move(oldLeaf);
        } else {
            n->first = std::move(oldLeaf);
            n->second = std::move(sub);
        }
        return true;
    }
    if (attachPaneTreeAt(n->first.get(), targetPane, sub, dir))
        return true;
    return attachPaneTreeAt(n->second.get(), targetPane, sub, dir);
}

bool App::splitPaneLeaf(PaneNode* n, int target, int newId, DropDir dir) {
    if (!n)
        return false;
    if (n->isLeaf()) {
        if (n->pane != target)
            return false;
        int oldId = n->pane;
        auto oldLeaf = std::make_unique<PaneNode>();
        oldLeaf->pane = oldId;
        auto newLeaf = std::make_unique<PaneNode>();
        newLeaf->pane = newId;
        n->pane = -1;
        n->splitX = (dir == DropDir::Left || dir == DropDir::Right);
        n->ratio = 50;
        if (dir == DropDir::Left) {
            n->first = std::move(newLeaf);
            n->second = std::move(oldLeaf);
        } else if (dir == DropDir::Right) {
            n->first = std::move(oldLeaf);
            n->second = std::move(newLeaf);
        } else if (dir == DropDir::Top) {
            n->first = std::move(newLeaf);
            n->second = std::move(oldLeaf);
        } else {
            n->first = std::move(oldLeaf);
            n->second = std::move(newLeaf);
        }
        return true;
    }
    if (splitPaneLeaf(n->first.get(), target, newId, dir))
        return true;
    return splitPaneLeaf(n->second.get(), target, newId, dir);
}

bool App::removePaneLeaf(std::unique_ptr<PaneNode>& n, int id, int& candidate) {
    if (!n)
        return false;
    if (n->isLeaf()) {
        if (n->pane == id) {
            n.reset();
            candidate = -1;
            return true;
        }
        return false;
    }
    if (removePaneLeaf(n->first, id, candidate)) {
        if (!n->first) {
            if (n->second) {
                candidate = firstLeafId(n->second.get());
                n = std::move(n->second);
            } else {
                n.reset();
            }
        }
        return true;
    }
    if (removePaneLeaf(n->second, id, candidate)) {
        if (!n->second) {
            if (n->first) {
                candidate = firstLeafId(n->first.get());
                n = std::move(n->first);
            } else {
                n.reset();
            }
        }
        return true;
    }
    return false;
}

void App::openSplitFromTab(int tabId, int targetPane, DropDir dir) {
    if (!paneRoot || tabId < 0 || tabId >= (int)tabs.size() ||
        targetPane < 0 || targetPane >= (int)panes.size() ||
        !panes[targetPane].alive)
        return;

    saveActivePane();

    if (tabId == activeTab) {
        int oldActive = activePane;
        ViewState copy = panes[oldActive].view;
        int newId = (int)panes.size();
        panes.emplace_back();
        panes[newId].alive = true;
        panes[newId].view = std::move(copy);
        panes[newId].loading = true;
        PaneNode* targetNode = findPaneLeaf(paneRoot.get(), targetPane);
        if (!splitPaneLeaf(paneRoot.get(), targetPane, newId, dir)) {
            panes.pop_back();
            return;
        }
        startSplitAnim(targetNode, dir == DropDir::Left || dir == DropDir::Top);
        paneCount++;
        panes[oldActive].loading = false;
        activePane = newId;
        loadPaneIntoActive(newId);
        setStatus(i18n::tr(i18n::Key::SplitOpenedStatus));
        return;
    }

    TabState& srcTab = tabs[tabId];
    if (!srcTab.saved || !srcTab.saved->root) {
        auto ws = std::make_unique<Workspace>();
        ws->root = std::make_unique<PaneNode>();
        ws->root->pane = 0;
        ws->panes.emplace_back();
        ws->panes[0].view = static_cast<const ViewState&>(srcTab);
        ws->panes[0].loading = true;
        ws->activePane = 0;
        ws->paneCount = 1;
        srcTab.saved = std::move(ws);
    }
    auto ws = std::move(srcTab.saved);
    int base = (int)panes.size();
    int srcCount = ws->paneCount;
    remapPaneTree(ws->root.get(), base);
    int focusId = base + ws->activePane;
    bool focusOk = ws->activePane >= 0 &&
                   ws->activePane < (int)ws->panes.size() &&
                   ws->panes[ws->activePane].alive;
    if (!focusOk) {
        int leaf = firstLeafId(ws->root.get());
        focusId = leaf >= 0 ? leaf : base;
    }
    std::unique_ptr<PaneNode> sub = std::move(ws->root);
    PaneNode* targetNode = findPaneLeaf(paneRoot.get(), targetPane);
    if (!attachPaneTreeAt(paneRoot.get(), targetPane, sub, dir)) {
        remapPaneTree(sub.get(), -base);
        ws->root = std::move(sub);
        srcTab.saved = std::move(ws);
        return;
    }
    startSplitAnim(targetNode, dir == DropDir::Left || dir == DropDir::Top);
    panes.reserve(panes.size() + ws->panes.size());
    for (PaneState& ps : ws->panes) {
        ps.rect = Rect{};
        ps.closeRect = Rect{};
        panes.push_back(std::move(ps));
    }
    paneCount += srcCount;

    int oldActivePane = activePane;
    int oldActiveTab = activeTab;
    tabs.erase(tabs.begin() + tabId);
    if (tabId < oldActiveTab)
        activeTab = oldActiveTab - 1;
    if (oldActivePane >= 0 && oldActivePane < (int)panes.size())
        panes[oldActivePane].loading = false;
    if (activeTab >= 0 && activeTab < (int)tabs.size() && !panes.empty())
        static_cast<ViewState&>(tabs[activeTab]) = panes[0].view;
    activePane = focusId;
    loadPaneIntoActive(focusId);
    setStatus(i18n::tr(i18n::Key::SplitOpenedStatus));
}

void App::closePane(int id) {
    if (!paneRoot || id <= 0 || id >= (int)panes.size() ||
        !panes[id].alive)
        return;

    saveActivePane();
    bool wasActive = (activePane == id);
    int candidate = -1;
    if (!removePaneLeaf(paneRoot, id, candidate))
        return;

    PaneState restored;
    restored.alive = true;
    restored.view = panes[id].view;
    restored.allEntries = std::move(panes[id].allEntries);
    restored.entries = std::move(panes[id].entries);
    restored.loading = false;

    panes[id].alive = false;
    panes[id].allEntries.clear();
    panes[id].entries.clear();
    panes[id].rect = Rect{};
    panes[id].closeRect = Rect{};
    paneCount = std::max(1, paneCount - 1);

    if (wasActive) {
        if (candidate < 0 || candidate >= (int)panes.size() ||
            !panes[candidate].alive)
            candidate = firstLeafId(paneRoot.get());
        if (candidate < 0)
            candidate = 0;
        panes[candidate].loading = false;
        activePane = candidate;
        loadPaneIntoActive(candidate);
    }

    TabState nt;
    static_cast<ViewState&>(nt) = restored.view;
    auto ws = std::make_unique<Workspace>();
    ws->root = std::make_unique<PaneNode>();
    ws->root->pane = 0;
    ws->panes.push_back(std::move(restored));
    ws->activePane = 0;
    ws->paneCount = 1;
    nt.saved = std::move(ws);
    if (activeTab >= 0 && activeTab < (int)tabs.size()) {
        if (!panes.empty())
            static_cast<ViewState&>(tabs[activeTab]) = panes[0].view;
        tabs.insert(tabs.begin() + activeTab + 1, std::move(nt));
    }
    setStatus(i18n::tr(i18n::Key::SplitClosedStatus));
}

void App::switchTab(int idx) {
    if (idx < 0 || idx >= (int)tabs.size() || idx == activeTab)
        return;
    saveActiveTabWorkspace();
    loadTabWorkspace(idx);
}

void App::newTab() {
    saveActiveTabWorkspace();
    ViewState v;
    v.current = current;
    v.history.push_back(current);
    v.sortKey = sortKey;
    v.sortAsc = sortAsc;
    TabState t;
    static_cast<ViewState&>(t) = std::move(v);
    tabs.push_back(std::move(t));
    loadTabWorkspace((int)tabs.size() - 1);
    setStatus(i18n::tr(i18n::Key::NewTabStatus));
}

void App::closeTab(int idx) {
    if (idx < 0 || idx >= (int)tabs.size())
        return;
    bool wasActive = (idx == activeTab);
    if (wasActive)
        saveActiveTabWorkspace();
    tabs.erase(tabs.begin() + idx);
    if (tabs.empty()) {
        shouldQuit = true;
        activeTab = -1;
        return;
    }
    if (idx < activeTab)
        --activeTab;
    else if (wasActive)
        activeTab = std::min(idx, (int)tabs.size() - 1);
    if (wasActive) {
        loadTabWorkspace(activeTab);
    } else if (activeTab >= 0 && activeTab < (int)tabs.size() &&
               !panes.empty()) {
        static_cast<ViewState&>(tabs[activeTab]) = panes[0].view;
    }
    setStatus(i18n::tr(i18n::Key::CloseTabStatus));
}

void App::drawTabs() {
    tabButtons.clear();
    tabCloseButtons.clear();
    newTabRect = Rect{};
    minimizeAppRect = Rect{toolbarY, COLS - 6, 1, 3};
    closeAppRect = Rect{toolbarY, COLS - 3, 1, 3};
    wput(stdscr, toolbarY, 0, COLS, "", attrChrome);
    bool minAppHover = mouseHover() && minimizeAppRect.contains(mouseY, mouseX);
    wput(stdscr, toolbarY, COLS - 6, 3, " - ",
         minAppHover ? (attrHover | A_BOLD) : (attrChrome | A_BOLD));
    bool closeAppHover = mouseHover() && closeAppRect.contains(mouseY, mouseX);
    wput(stdscr, toolbarY, COLS - 3, 3, " × ",
         closeAppHover ? attrCloseHover : (attrChrome | A_BOLD));

    int limit = std::max(0, COLS - 7);
    std::vector<std::string> labels;
    std::vector<int> widths;
    for (size_t i = 0; i < tabs.size(); ++i) {
        fs::path p;
        if ((int)i == activeTab) {
            if (activePane == 0)
                p = current;
            else if (!panes.empty() && panes[0].alive)
                p = panes[0].view.current;
            else
                p = tabs[i].current;
        } else {
            p = tabs[i].current;
        }
        std::string name = displayName(p);
        name = utf8Clip(sanitize(name), 20);
        std::string lab = " " + name + " ";
        labels.push_back(lab);
        widths.push_back(utf8Cols(lab) + 2);
    }

    int first = 0;
    if (!tabs.empty()) {
        first = activeTab;
        if (first < 0)
            first = 0;
        if (first >= (int)tabs.size())
            first = (int)tabs.size() - 1;
        int used = widths[first];
        while (first > 0) {
            int add = widths[first - 1] + 1;
            if (used + add > limit)
                break;
            used += add;
            --first;
        }
    }

    int x = 0;
    for (int i = first; i < (int)tabs.size(); ++i) {
        if (x + widths[i] > limit)
            break;
        int lw = utf8Cols(labels[i]);
        Rect tabR{toolbarY, x, 1, widths[i]};
        Rect closeR{toolbarY, x + lw, 1, 2};
        bool closeHover = mouseHover() && closeR.contains(mouseY, mouseX);
        bool tabHover = !closeHover && mouseHover() && tabR.contains(mouseY, mouseX);
        chtype attr = (i == activeTab) ? (attrSel | A_BOLD) : attrChrome;
        if (tabHover || closeHover)
            attr = (i == activeTab) ? (attrSelHover | A_BOLD) : attrHover;
        chtype closeAttr = closeHover
                            ? ((i == activeTab) ? (attrSelHover | A_BOLD)
                                               : (attrHover | A_BOLD))
                            : attr;
        wput(stdscr, toolbarY, x, lw, labels[i], attr);
        wput(stdscr, toolbarY, x + lw, 2, "× ", closeAttr);
        tabButtons.push_back(Btn{tabR, i});
        tabCloseButtons.push_back(Btn{closeR, i});
        x += widths[i];
        if (i + 1 < (int)tabs.size() && x < limit) {
            wput(stdscr, toolbarY, x, 1, "│", attrChrome | A_DIM);
            ++x;
        }
    }
    if (x + 3 <= limit) {
        Rect nr{toolbarY, x, 1, 3};
        bool hov = mouseHover() && nr.contains(mouseY, mouseX);
        wput(stdscr, toolbarY, x, 3, " + ",
             hov ? (attrHover | A_BOLD) : (attrChrome | A_BOLD));
        newTabRect = nr;
    }
}

void App::drawAddress() {
    wput(stdscr, addrY, addrX, addrW, "", attrChrome);
    int rightLimit = searchBoxRect.w > 0 ? searchBoxRect.x - 1
                                         : addrX + addrW - 1;

    toolbarButtons.clear();
    struct Def {
        int id;
        const char* label;
        bool enabled;
    };
    Def defs[] = {
        {1, "‹", histPos > 0},
        {2, "›", histPos + 1 < (int)history.size()},
        {3, "↑", current != current.root_path()},
    };
    int x = addrX + 1;
    for (const auto& d : defs) {
        std::string label = std::string(" ") + d.label + " ";
        int w = utf8Cols(label);
        if (x + w >= rightLimit)
            break;
        Rect r{addrY, x, 1, w};
        bool hov = d.enabled && mouseHover() && r.contains(mouseY, mouseX);
        chtype attr = d.enabled ? ((hov ? attrSelHover : attrSel) | A_BOLD)
                             : (attrChrome | A_DIM);
        wput(stdscr, addrY, x, w, label, attr);
        toolbarButtons.push_back(Btn{r, d.id, d.enabled});
        x += w + 1;
    }
    int startX = x;
    crumbAreaX = startX;

    if (pathEditing) {
        crumbRects.clear();
        crumbPaths.clear();
        int fieldW = rightLimit - startX;
        if (fieldW > 0)
            drawInput(stdscr, addrY, startX, fieldW, pathInput, pathCursor,
                      attrChrome | A_BOLD);
        drawSearchBox();
        return;
    }

    if (inTrash()) {
        crumbRects.clear();
        crumbPaths.clear();
        std::string lab = std::string(ICON_TRASH) + " " + i18n::tr(i18n::Key::Trash);
        int lw = utf8Cols(lab);
        if (startX + lw <= rightLimit) {
            Rect r{addrY, startX, 1, lw};
            bool hov = mouseHover() && r.contains(mouseY, mouseX);
            wput(stdscr, addrY, startX, lw, lab,
                 hov ? (attrHover | A_BOLD) : (attrChrome | A_BOLD));
            crumbRects.push_back(r);
            crumbPaths.push_back(trashFiles);
        }
        drawSearchBox();
        return;
    }

    std::vector<fs::path> chain;
    fs::path p = current;
    while (true) {
        chain.push_back(p);
        fs::path par = p.parent_path();
        if (par == p || par.empty())
            break;
        p = par;
    }
    std::reverse(chain.begin(), chain.end());

    std::vector<std::string> labels;
    for (size_t i = 0; i < chain.size(); ++i) {
        if (i == 0) {
            labels.push_back(plat::rootLabel(chain[i]));
        } else {
            std::string nm = plat::pathToUtf8(chain[i].filename());
            labels.push_back(nm.empty() ? sanitize(plat::pathToUtf8(chain[i]))
                                        : sanitize(nm));
        }
    }

    const int sepW = utf8Cols(" › ");
    const int ellW = utf8Cols("… › ");
    int avail = rightLimit - startX;

    int totalW = 0;
    for (size_t i = 0; i < labels.size(); ++i)
        totalW += utf8Cols(labels[i]) + (i ? sepW : 0);

    std::vector<int> idx;
    bool ell = false;
    if (totalW <= avail) {
        for (size_t i = 0; i < labels.size(); ++i)
            idx.push_back((int)i);
    } else {
        int budget = avail - ellW;
        int used = 0;
        for (int i = (int)labels.size() - 1; i >= 0; --i) {
            int lw = utf8Cols(labels[i]);
            int add = lw + (idx.empty() ? 0 : sepW);
            if (used + add > budget)
                break;
            used += add;
            idx.push_back(i);
        }
        std::reverse(idx.begin(), idx.end());
        ell = idx.size() < labels.size();
    }

    crumbRects.clear();
    crumbPaths.clear();
    x = startX;
    if (ell) {
        wput(stdscr, addrY, x, ellW, "… › ", attrChrome | A_DIM);
        x += ellW;
    }
    bool first = true;
    for (int i : idx) {
        if (!first) {
            wput(stdscr, addrY, x, sepW, " › ", attrChrome | A_DIM);
            x += sepW;
        }
        std::string lab = labels[i];
        int lw = utf8Cols(lab);
        if (x + lw > rightLimit)
            break;
        Rect r{addrY, x, 1, lw};
        bool hov = mouseHover() && r.contains(mouseY, mouseX);
        wput(stdscr, addrY, x, lw, lab,
             hov ? (attrHover | A_BOLD) : (attrChrome | A_BOLD));
        crumbRects.push_back(r);
        crumbPaths.push_back(chain[i]);
        x += lw;
        first = false;
    }
    drawSearchBox();
}

void App::drawSearchBox() {
    if (searchBoxRect.w <= 0)
        return;
    int x = searchBoxRect.x;
    int w = searchBoxRect.w;
    bool hov = mouseHover() && searchBoxRect.contains(mouseY, mouseX);
    chtype attr;
    if (searchEditing)
        attr = attrSel | A_BOLD;
    else if (hov)
        attr = !searchQuery.empty() ? (attrSelHover | A_BOLD)
                                    : (attrHover | A_BOLD);
    else if (!searchQuery.empty())
        attr = attrChrome | A_BOLD;
    else
        attr = attrChrome | A_DIM;

    int inner = std::max(0, w - 2);
    if (searchEditing) {
        wput(stdscr, addrY, x, w, "", attr);
        wput(stdscr, addrY, x, 1, "[", attr);
        drawInput(stdscr, addrY, x + 1, inner, searchQuery, searchCursor, attr);
        wput(stdscr, addrY, x + w - 1, 1, "]", attr);
        return;
    }
    std::string text;
    if (!searchQuery.empty()) {
        text = utf8Clip(sanitize(searchQuery), inner);
    } else {
        text = utf8Clip(i18n::tr(i18n::Key::SearchPlaceholder), inner);
    }
    wput(stdscr, addrY, x, w, "[" + fitCols(text, inner) + "]", attr);
}

void App::drawSidebar() {
    sidebarRects.clear();
    sidebarIndex.clear();
    if (sidebarW <= 0)
        return;

    int y = contentTop;
    wput(stdscr, y, 0, sidebarW, i18n::tr(i18n::Key::QuickAccess), A_BOLD);
    y++;

    for (size_t i = 0; i < quickItems.size(); ++i) {
        if (y > contentBottom)
            break;
        const Quick& q = quickItems[i];
        bool active = samePathFast(current, q.path);
        Rect r{y, 0, 1, sidebarW};
        bool hov = mouseHover() && r.contains(mouseY, mouseX);
        chtype attr;
        if (active)
            attr = (hov ? attrSelHover : attrSel) | A_BOLD;
        else
            attr = hov ? attrHover : 0;
        std::string text = "  " + q.icon + "  " + q.label;
        wput(stdscr, y, 0, sidebarW, text, attr);
        sidebarRects.push_back(r);
        sidebarIndex.push_back((int)i);
        y++;
    }

    for (int yy = contentTop; yy <= contentBottom; ++yy)
        mvaddch(yy, sidebarW, ACS_VLINE | A_DIM);
}

App::PaneList App::activePaneList() {
    PaneList st;
    st.entries = &entries;
    st.selected = &selected;
    st.cursor = cursor;
    st.scroll = scroll;
    st.sortKey = sortKey;
    st.sortAsc = sortAsc;
    st.loading = dirLoading;
    st.focused = true;
    st.hasSearch = !searchQuery.empty();
    return st;
}

void App::drawList() {
    PaneList st = activePaneList();
    drawPaneList(st, headerY, rowsTop, rowsBottom, visibleRows, listX, listW,
                 activeCols, true);
}

void App::drawPaneList(const PaneList& st, int headerY, int rowsTop, int rowsBottom,
                       int visibleRows, int listX, int listW, const Columns& cols,
                       bool recordHitRects) {
    const std::vector<Entry>& ents = *st.entries;
    const std::set<std::string>& selSet = *st.selected;
    wput(stdscr, headerY, listX, listW, "", attrChrome);
    auto mark = [&](SortKey k) -> std::string {
        if (st.sortKey != k)
            return "";
        return st.sortAsc ? " ↑" : " ↓";
    };
    Rect hName{headerY, cols.nameX, 1, cols.nameW};
    Rect hDate{headerY, cols.dateX, 1, cols.dateW};
    Rect hType{headerY, cols.typeX, 1, cols.typeW};
    Rect hSize{headerY, cols.sizeX, 1, cols.sizeW};
    bool hovActive = st.focused && mouseHover();
    bool hovName = hovActive && hName.contains(mouseY, mouseX);
    bool hovDate = hovActive && hDate.contains(mouseY, mouseX);
    bool hovType = hovActive && hType.contains(mouseY, mouseX);
    bool hovSize = hovActive && hSize.contains(mouseY, mouseX);
    if (recordHitRects) {
        headerNameR = hName;
        headerDateR = hDate;
        headerTypeR = hType;
        headerSizeR = hSize;
    }
    if (cols.nameW > 0) {
        if (hovName)
            wput(stdscr, headerY, cols.nameX, cols.nameW, "", attrHover);
        wput(stdscr, headerY, cols.nameX, cols.nameW,
             i18n::tr(i18n::Key::ColName) + mark(SortKey::Name),
             hovName ? (attrHover | A_BOLD) : (attrChrome | A_BOLD));
    }
    if (cols.dateW > 0) {
        if (hovDate)
            wput(stdscr, headerY, cols.dateX, cols.dateW, "", attrHover);
        wput(stdscr, headerY, cols.dateX, cols.dateW,
             i18n::tr(i18n::Key::ColDate) + mark(SortKey::Date),
             hovDate ? (attrHover | A_BOLD) : (attrChrome | A_BOLD));
    }
    if (cols.typeW > 0) {
        if (hovType)
            wput(stdscr, headerY, cols.typeX, cols.typeW, "", attrHover);
        wput(stdscr, headerY, cols.typeX, cols.typeW,
             i18n::tr(i18n::Key::ColType) + mark(SortKey::Type),
             hovType ? (attrHover | A_BOLD) : (attrChrome | A_BOLD));
    }
    if (cols.sizeW > 0) {
        if (hovSize)
            wput(stdscr, headerY, cols.sizeX, cols.sizeW, "", attrHover);
        wput(stdscr, headerY, cols.sizeX, cols.sizeW,
             fitRight(i18n::tr(i18n::Key::ColSize) + mark(SortKey::Size),
                      cols.sizeW - 1),
             hovSize ? (attrHover | A_BOLD) : (attrChrome | A_BOLD));
    }

    if (visibleRows <= 0)
        return;

    if (ents.empty()) {
        i18n::Key key = st.loading ? i18n::Key::LoadingDirectory
                                   : (st.hasSearch ? i18n::Key::NoSearchResults
                                                   : i18n::Key::EmptyFolder);
        std::string msg = i18n::tr(key);
        wput(stdscr, rowsTop, listX, listW, centerCols(msg, listW), A_DIM);
        return;
    }

    bool scrollable = visibleRows > 0 && (int)ents.size() > visibleRows;
    int sbLeft = listX + std::max(0, listW - 2);
    int hoverIdx = -1;
    if (st.focused && mouseHover() && mouseY >= rowsTop && mouseY <= rowsBottom &&
        mouseX >= listX && mouseX < listX + listW &&
        !(scrollable && mouseX >= sbLeft)) {
        int idx = st.scroll + (mouseY - rowsTop);
        if (idx >= 0 && idx < (int)ents.size())
            hoverIdx = idx;
    }

    for (int r = 0; r < visibleRows; ++r) {
        int i = st.scroll + r;
        int y = rowsTop + r;
        if (i >= (int)ents.size())
            break;
        const Entry& e = ents[i];
        bool sel = selSet.count(e.name) > 0;
        bool cur = (i == st.cursor);
        bool highlight = sel || cur;
        bool hovered = (i == hoverIdx);
        chtype base;
        if (st.focused)
            base = highlight ? (hovered ? attrSelHover : attrSel)
                             : (hovered ? attrHover : 0);
        else
            base = highlight ? attrChrome : 0;
        if (hovered)
            wput(stdscr, y, listX, listW, "", base);
        chtype nameAttr = base;
        if (e.isDir || cur)
            nameAttr |= A_BOLD;
        chtype metaAttr = (highlight || hovered) ? base : A_DIM;

        std::string icon = e.isLink ? ICON_LINK : (e.isDir ? ICON_DIR : ICON_FILE);
        std::string nameText = icon + " " + sanitize(e.name);
        wput(stdscr, y, cols.nameX, cols.nameW, nameText, nameAttr);
        if (cols.dateW > 0)
            wput(stdscr, y, cols.dateX, cols.dateW, formatTime(e.mtime), metaAttr);
        if (cols.typeW > 0)
            wput(stdscr, y, cols.typeX, cols.typeW, e.type, metaAttr);
        if (cols.sizeW > 0) {
            std::string sizeText = e.isDir ? "<DIR>" : humanSize(e.size);
            wput(stdscr, y, cols.sizeX, cols.sizeW,
                 fitRight(sizeText, cols.sizeW - 1), metaAttr);
        }
    }
}

void App::scrollToMouse(int y) {
    int total = (int)entries.size();
    int maxScroll = std::max(0, total - visibleRows);
    if (maxScroll <= 0)
        return;
    int trackTop = scrollTrackRect.h > 0 ? scrollTrackRect.y : rowsTop;
    int trackH = scrollTrackRect.h > 0 ? scrollTrackRect.h : visibleRows;
    int thumbH = scrollThumbRect.h > 0 ? scrollThumbRect.h : 1;
    if (trackH <= thumbH) {
        scroll = 0;
        return;
    }
    int span = trackH - thumbH;
    int thumbTop = std::clamp(y - scrollbarDragOffset, trackTop, trackTop + span);
    scroll = (int)((long long)(thumbTop - trackTop) * maxScroll / span);
    scroll = std::clamp(scroll, 0, maxScroll);
}

void App::drawPaneScrollbar(const PaneList& st, int rowsTop, int rowsBottom,
                            int visibleRows, int scrollX, bool interactive) {
    (void)rowsBottom;
    if (interactive)
        scrollThumbRect = scrollTrackRect = Rect{};
    int total = st.entries ? (int)st.entries->size() : 0;
    if (visibleRows <= 0 || total <= visibleRows) {
        if (interactive) {
            scrollbarVisible = false;
            scrollbarHover = false;
            scrollbarDragging = false;
        }
        return;
    }
    if (interactive)
        scrollbarVisible = true;

    int trackTop = rowsTop;
    int trackH = visibleRows;
    bool active = interactive && (scrollbarHover || scrollbarDragging);
    int x0 = scrollX;

    int thumbH = (int)((long long)trackH * visibleRows / total);
    if (thumbH < 1)
        thumbH = 1;
    if (thumbH > trackH)
        thumbH = trackH;
    int maxScroll = total - visibleRows;
    if (maxScroll < 1)
        maxScroll = 1;
    int pos = std::clamp(st.scroll, 0, maxScroll);
    int thumbTop = trackTop;
    if (trackH > thumbH)
        thumbTop += (int)((long long)(trackH - thumbH) * pos / maxScroll);

    chtype thumbAttr = active ? (attrHover | A_BOLD) : (attrChrome | A_BOLD);
    for (int y = thumbTop; y < thumbTop + thumbH; ++y)
        wput(stdscr, y, x0, 1, active ? "┃" : "⏐", thumbAttr);
    if (interactive) {
        scrollThumbRect = Rect{thumbTop, x0, thumbH, 1};
        scrollTrackRect = Rect{trackTop, x0, trackH, 1};
    }
}

void App::drawScrollbar() {
    PaneList st = activePaneList();
    drawPaneScrollbar(st, rowsTop, rowsBottom, visibleRows,
                      listX + std::max(0, listW - 1), true);
}

void App::drawInactiveAddress(int x, int y, int w, const ViewState& st) {
    if (w <= 0)
        return;
    wput(stdscr, y, x, w, "", attrChrome);
    std::string path = sanitize(plat::pathToUtf8(st.current));
    wput(stdscr, y, x, w, fitLeftCols("  " + path, w), attrChrome | A_BOLD);
}

void App::drawSplitClose() {
    for (int id = 1; id < (int)panes.size(); ++id) {
        if (!panes[id].alive || panes[id].closeRect.w <= 0)
            continue;
        Rect r = panes[id].closeRect;
        bool hov = mouseHover() && r.contains(mouseY, mouseX);
        wput(stdscr, r.y, r.x, r.w, fitCols(" × ", r.w),
             hov ? (attrHover | A_BOLD) : (attrChrome | A_BOLD));
    }
}

void App::drawDropPreview() {
    if (tabDragId < 0 || !leftButtonDown || !mouseValid)
        return;
    int id = paneAt(mouseX, mouseY);
    if (id < 0)
        return;
    Rect r = panes[id].rect;
    if (r.w <= 0 || r.h <= 0)
        return;
    DropDir dir = dropDirFor(r, mouseX, mouseY);
    auto half = [](int total) {
        if (total <= 1)
            return std::max(0, total);
        return std::clamp((int)std::lround(total * 0.5), 1, total - 1);
    };
    int midX = r.x + half(r.w);
    int midY = r.y + half(r.h);
    int mx = r.x, my = r.y, mw = r.w, mh = r.h;
    if (dir == DropDir::Left) {
        mw = midX - r.x;
    } else if (dir == DropDir::Right) {
        mx = midX;
        mw = r.x + r.w - midX;
    } else if (dir == DropDir::Top) {
        mh = midY - r.y;
    } else {
        my = midY;
        mh = r.y + r.h - midY;
    }
    drawTintMask(my, mx, mh, mw, attrDrop);
}

void App::drawDragHint() {
    if (tabDragId < 0 || !leftButtonDown || !mouseValid)
        return;
    if (paneAt(mouseX, mouseY) < 0)
        return;
    std::string hint = i18n::tr(i18n::Key::SplitDropHint);
    int x = taskButtonRect.w + 1;
    int w = COLS - x;
    if (w <= 0)
        return;
    int hw = std::min(utf8Cols(hint), w);
    int hx = x + std::max(0, (w - hw) / 2);
    wput(stdscr, statusY, hx, hw, utf8Clip(hint, hw), attrSel | A_BOLD);
}

void App::drawStatus() {
    wput(stdscr, statusY, 0, COLS, "", attrChrome);

    std::string left;
    if (!statusMessage.empty()) {
        left = sanitize(statusMessage);
    } else {
        left = i18n::tf(i18n::Key::StatusTotal, entries.size(),
                        i18n::itemWord(entries.size()).c_str());
        int sc = 0;
        uintmax_t sb = 0;
        for (const auto& e : entries) {
            if (selected.count(e.name)) {
                sc++;
                if (!e.isDir)
                    sb += e.size;
            }
        }
        if (sc > 0) {
            left += i18n::tf(i18n::Key::StatusSelected, (std::size_t)sc,
                             i18n::itemWord((std::size_t)sc).c_str());
            if (sb > 0)
                left += i18n::tf(i18n::Key::StatusSelectedSize,
                                 humanSize(sb).c_str());
        }
        if (!clipboard.empty()) {
            std::string suffix = i18n::tr(clipboardCut ? i18n::Key::ClipboardCutSuffix
                                                       : i18n::Key::ClipboardCopySuffix);
            left += i18n::tf(i18n::Key::StatusClipboard, clipboard.size(),
                             i18n::itemWord(clipboard.size()).c_str(),
                             suffix.c_str());
        }
    }

    std::string freeText = freeOk ? humanSize(freeBytes)
                                  : i18n::tr(i18n::Key::Unknown);
    std::string right = i18n::tf(i18n::Key::FreeSpace, freeText.c_str());
    int rw = utf8Cols(right);
    int rx = COLS - rw - 1;
    if (rx > 1)
        wput(stdscr, statusY, rx, rw, right, attrChrome | A_DIM);

    if (taskButtonRect.w > 0) {
        static const char frames[] = "|/-\\";
        int running = taskManager.runningCount();
        std::string label = i18n::tr(i18n::Key::TaskCenter);
        std::string text = running > 0
                               ? std::string(1, frames[spinnerFrame % 4]) + " " + label
                               : "  " + label;
        bool hovered = mouseValid && taskButtonRect.contains(mouseY, mouseX);
        chtype attr = hovered ? attrSelHover
                              : (running > 0 ? attrTask : (attrChrome | A_DIM));
        wput(stdscr, statusY, 0, taskButtonRect.w, text, attr);
    }

    int leftX = taskButtonRect.w + 1;
    int lw = rx > leftX ? rx - leftX - 1 : 0;
    if (lw > 0)
        wput(stdscr, statusY, leftX, lw, left, attrChrome);
}

void App::applySearchFilter(bool selectFirst) {
    std::string keepName = currentName();
    std::string keepAnchorName;
    if (anchor >= 0 && anchor < (int)entries.size())
        keepAnchorName = entries[anchor].name;
    int oldCursor = cursor;

    entries.clear();
    std::string key = asciiLower(searchQuery);
    for (const auto& e : allEntries) {
        if (!key.empty()) {
            std::string nm = asciiLower(sanitize(e.name));
            if (nm.find(key) == std::string::npos)
                continue;
        }
        entries.push_back(e);
    }

    std::set<std::string> visible;
    for (const auto& e : entries)
        visible.insert(e.name);
    for (auto sit = selected.begin(); sit != selected.end();) {
        if (!visible.count(*sit))
            sit = selected.erase(sit);
        else
            ++sit;
    }

    if (entries.empty()) {
        cursor = 0;
        scroll = 0;
        anchor = 0;
        selected.clear();
        return;
    }
    if (selectFirst) {
        cursor = 0;
        scroll = 0;
        anchor = 0;
        selected.clear();
        selected.insert(entries[0].name);
        return;
    }

    auto findName = [this](const std::string& nm) {
        if (nm.empty())
            return -1;
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].name == nm)
                return (int)i;
        return -1;
    };
    int ci = findName(keepName);
    cursor = ci >= 0 ? ci : std::clamp(oldCursor, 0, (int)entries.size() - 1);
    int ai = findName(keepAnchorName);
    anchor = ai >= 0 ? ai : cursor;
    ensureVisible();
}

void App::clearSearch() {
    searchQuery.clear();
    searchEditing = false;
    searchCursor = 0;
    searchActive = false;
    searchBuf.clear();
    statusMessage.clear();
    applySearchFilter(false);
    if (selected.empty() && !entries.empty())
        selected.insert(entries[cursor].name);
}

void App::updateSearchResults() {
    searchActive = false;
    statusMessage.clear();
    if (searchQuery.empty()) {
        applySearchFilter(false);
        if (selected.empty() && !entries.empty())
            selected.insert(entries[cursor].name);
    } else {
        applySearchFilter(true);
    }
}

void App::removeLastSearchChar() {
    if (searchCursor == 0)
        return;
    size_t p = prevUtf8Pos(searchQuery, searchCursor);
    searchQuery.erase(p, searchCursor - p);
    searchCursor = p;
    updateSearchResults();
}

void App::deleteForwardSearchChar() {
    if (searchCursor >= searchQuery.size())
        return;
    size_t p = nextUtf8Pos(searchQuery, searchCursor);
    searchQuery.erase(searchCursor, p - searchCursor);
    updateSearchResults();
}

void App::startPathEdit() {
    ++pathCompletionGeneration;
    pathInput = plat::pathToUtf8(current);
    pathCursor = pathInput.size();
    pathEditing = true;
    searchEditing = false;
    searchActive = false;
    statusMessage.clear();
}

void App::commitPathInput() {
    ++pathCompletionGeneration;
    std::string raw = pathInput;
    pathEditing = false;
    if (raw.empty())
        return;

    fs::path target;
    if (raw[0] == '~' &&
        (raw.size() == 1 || raw[1] == '/' || raw[1] == '\\')) {
        fs::path home = plat::homeDir();
        target = raw.size() == 1 ? home
                                 : home / plat::pathFromUtf8(raw.substr(2));
    } else {
        target = plat::pathFromUtf8(raw);
    }
    if (target.empty())
        return;
    if (!target.is_absolute())
        target = current / target;
    target = target.lexically_normal();
    while (target.filename().empty() && !target.parent_path().empty() &&
           target.parent_path() != target)
        target = target.parent_path();
    navigate(target);
}

void App::removeLastPathChar() {
    ++pathCompletionGeneration;
    statusMessage.clear();
    if (pathCursor == 0)
        return;
    size_t p = prevUtf8Pos(pathInput, pathCursor);
    pathInput.erase(p, pathCursor - p);
    pathCursor = p;
}

void App::deleteForwardPathChar() {
    ++pathCompletionGeneration;
    statusMessage.clear();
    if (pathCursor >= pathInput.size())
        return;
    size_t p = nextUtf8Pos(pathInput, pathCursor);
    pathInput.erase(pathCursor, p - pathCursor);
}

void App::requestPathCompletion() {
    std::string raw = pathInput;
    if (raw.empty())
        return;
    char sep = static_cast<char>(fs::path::preferred_separator);
    if (raw == "~") {
        ++pathCompletionGeneration;
        pathInput = "~" + std::string(1, sep);
        pathCursor = pathInput.size();
        statusMessage.clear();
        return;
    }

    std::string dirDisplay;
    std::string prefix;
    size_t sepPos = raw.find_last_of("/\\");
    if (sepPos == std::string::npos) {
        prefix = raw;
    } else {
        dirDisplay = raw.substr(0, sepPos + 1);
        prefix = raw.substr(sepPos + 1);
        sep = raw[sepPos];
    }

    fs::path base;
    if (dirDisplay.empty()) {
        base = current;
    } else if (dirDisplay[0] == '~' &&
               (dirDisplay.size() == 1 || dirDisplay[1] == '/' ||
                dirDisplay[1] == '\\')) {
        if (dirDisplay.size() == 1)
            base = plat::homeDir();
        else
            base = plat::homeDir() / plat::pathFromUtf8(dirDisplay.substr(2));
    } else {
        base = plat::pathFromUtf8(dirDisplay);
        if (!base.is_absolute())
            base = current / base;
    }
    base = base.lexically_normal();

    std::uint64_t gen = ++pathCompletionGeneration;
    statusMessage.clear();
    if (!pathCompleter.request(base, prefix, dirDisplay, sep, gen))
        statusMessage = i18n::tr(i18n::Key::NoSearchResults);
}

void App::applyPathCompletion(const PathCompletionResult& result) {
    if (!pathEditing || result.generation != pathCompletionGeneration)
        return;
    if (result.names.empty()) {
        statusMessage = i18n::tr(i18n::Key::NoSearchResults);
        return;
    }
    if (result.names.size() == 1) {
        std::string out = result.dirDisplay + result.names[0];
        if (!result.dirs.empty() && result.dirs[0])
            out += std::string(1, result.sep);
        pathInput = out;
        pathCursor = pathInput.size();
        statusMessage.clear();
        return;
    }

    std::vector<std::string> names = result.names;
    std::sort(names.begin(), names.end(),
              [](const std::string& a, const std::string& b) {
                  return plat::caseCmp(a.c_str(), b.c_str()) < 0;
              });
    size_t commonLen = names[0].size();
    for (size_t i = 1; i < names.size(); ++i) {
        size_t k = 0;
        size_t lim = std::min(commonLen, names[i].size());
        while (k < lim && names[0][k] == names[i][k])
            ++k;
        commonLen = k;
    }
    std::string common = names[0].substr(0, commonLen);
    if (common.size() > result.prefix.size() ||
        (common.size() == result.prefix.size() && common != result.prefix)) {
        pathInput = result.dirDisplay + common;
        pathCursor = pathInput.size();
        statusMessage.clear();
        return;
    }

    std::string msg;
    size_t shown = std::min<size_t>(names.size(), 8);
    for (size_t i = 0; i < shown; ++i) {
        if (i)
            msg += "  ";
        msg += sanitize(names[i]);
    }
    if (names.size() > shown)
        msg += " …";
    statusMessage = msg;
}

bool App::pollPathCompletion() {
    PathCompletionResult result;
    if (!pathCompleter.poll(result))
        return false;
    if (!pathEditing || result.generation != pathCompletionGeneration)
        return false;
    applyPathCompletion(result);
    return true;
}

void App::sortEntries() {
    std::sort(allEntries.begin(), allEntries.end(), [this](const Entry& a, const Entry& b) {
        if (a.isDir != b.isDir)
            return a.isDir;
        int cmp = 0;
        switch (sortKey) {
        case SortKey::Name:
            cmp = plat::caseCmp(a.name.c_str(), b.name.c_str());
            break;
        case SortKey::Date:
            cmp = (a.mtime < b.mtime) ? -1 : (a.mtime > b.mtime ? 1 : 0);
            break;
        case SortKey::Type:
            cmp = plat::caseCmp(a.type.c_str(), b.type.c_str());
            break;
        case SortKey::Size:
            cmp = (a.size < b.size) ? -1 : (a.size > b.size ? 1 : 0);
            break;
        }
        if (!sortAsc)
            cmp = -cmp;
        if (cmp == 0)
            cmp = plat::caseCmp(a.name.c_str(), b.name.c_str());
        return cmp < 0;
    });
    applySearchFilter(false);
}

void App::applySort(SortKey k) {
    if (sortKey == k)
        sortAsc = !sortAsc;
    else {
        sortKey = k;
        sortAsc = true;
    }
    std::string keep = currentName();
    std::string keepAnchor;
    if (anchor >= 0 && anchor < (int)entries.size())
        keepAnchor = entries[anchor].name;
    sortEntries();
    if (!keep.empty()) {
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].name == keep) {
                cursor = (int)i;
                break;
            }
        }
    }
    if (!keepAnchor.empty()) {
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].name == keepAnchor) {
                anchor = (int)i;
                break;
            }
        }
    }
    ensureVisible();
}

void App::refresh(bool fallbackToCwd) {
    refreshKeepName.clear();
    if (cursor >= 0 && cursor < (int)entries.size())
        refreshKeepName = entries[cursor].name;
    refreshKeepAnchor.clear();
    if (anchor >= 0 && anchor < (int)entries.size())
        refreshKeepAnchor = entries[anchor].name;
    refreshOldCursor = cursor;
    dirRestoreOnFailure = pendingRestoreOnFailure;
    pendingRestoreOnFailure = false;

    dirGeneration++;
    dirLoading = true;
    if (!dirLoader.request(current, showHidden, dirGeneration, fallbackToCwd)) {
        dirLoading = false;
        statusMessage = i18n::tf(i18n::Key::ReadDirFailed,
                                 i18n::tr(i18n::Key::Unknown).c_str());
    }
}

bool App::pollDirectory() {
    DirLoadResult result;
    if (!dirLoader.poll(result))
        return false;
    if (result.generation != dirGeneration)
        return false;

    dirLoading = false;
    bool restoreOnFailure = dirRestoreOnFailure;
    dirRestoreOnFailure = false;
    bool warnPermission = result.permissionDenied;
    fs::path deniedPath =
        result.deniedPath.empty() ? result.path : result.deniedPath;

    if (result.fallback) {
        current = result.path;
        if (history.empty()) {
            history.push_back(current);
            histPos = 0;
        } else if (histPos >= 0 && histPos < (int)history.size()) {
            history[histPos] = current;
        }
        if (activePane == 0 && !tabs.empty() && activeTab >= 0 &&
            activeTab < (int)tabs.size()) {
            tabs[activeTab].current = current;
            tabs[activeTab].history = history;
            tabs[activeTab].histPos = histPos;
        }
    }

    if (result.notDirectory) {
        if (restoreOnFailure) {
            current = dirPrevPath;
            history = dirPrevHistory;
            histPos = dirPrevHistPos;
            cursor = dirPrevCursor;
            scroll = dirPrevScroll;
            anchor = dirPrevAnchor;
            selected = dirPrevSelected;
        } else {
            allEntries.clear();
            entries.clear();
            selected.clear();
            cursor = 0;
            scroll = 0;
            anchor = 0;
            searchQuery.clear();
            searchEditing = false;
            searchCursor = 0;
            searchActive = false;
            searchBuf.clear();
            freeOk = false;
            freeBytes = 0;
        }
        pendingSelectName.clear();
        statusMessage = i18n::tf(
            i18n::Key::CannotOpen,
            sanitize(plat::pathToUtf8(result.path)).c_str());
        if (warnPermission)
            permissionDeniedDialog(deniedPath);
        return true;
    }

    if (restoreOnFailure && warnPermission) {
        current = dirPrevPath;
        history = dirPrevHistory;
        histPos = dirPrevHistPos;
        cursor = dirPrevCursor;
        scroll = dirPrevScroll;
        anchor = dirPrevAnchor;
        selected = dirPrevSelected;
        pendingSelectName.clear();
        statusMessage = i18n::tf(
            i18n::Key::CannotOpen,
            sanitize(plat::pathToUtf8(result.path)).c_str());
        permissionDeniedDialog(deniedPath);
        return true;
    }

    if (result.error || !result.errorText.empty()) {
        std::string msg = result.errorText;
        if (msg.empty() && result.error)
            msg = result.error.message();
        statusMessage = i18n::tf(i18n::Key::ReadDirFailed,
                                 sanitize(msg).c_str());
    }

    allEntries = std::move(result.entries);
    for (Entry& e : allEntries)
        e.type = typeFor(e.path, e.isDir, e.isLink);
    sortEntries();

    freeOk = result.freeOk;
    freeBytes = result.freeBytes;

    std::set<std::string> names;
    for (const auto& e : entries)
        names.insert(e.name);
    for (auto sit = selected.begin(); sit != selected.end();) {
        if (!names.count(*sit))
            sit = selected.erase(sit);
        else
            ++sit;
    }

    if (entries.empty()) {
        cursor = 0;
        scroll = 0;
        anchor = 0;
        selected.clear();
    } else {
        int idx = -1;
        if (!refreshKeepName.empty()) {
            for (size_t i = 0; i < entries.size(); ++i) {
                if (entries[i].name == refreshKeepName) {
                    idx = (int)i;
                    break;
                }
            }
        }
        if (idx >= 0)
            cursor = idx;
        else
            cursor = std::clamp(refreshOldCursor, 0, (int)entries.size() - 1);

        bool anchorFound = false;
        if (!refreshKeepAnchor.empty()) {
            for (size_t i = 0; i < entries.size(); ++i) {
                if (entries[i].name == refreshKeepAnchor) {
                    anchor = (int)i;
                    anchorFound = true;
                    break;
                }
            }
        }
        if (!anchorFound && (anchor < 0 || anchor >= (int)entries.size()))
            anchor = cursor;
        if (selected.empty())
            selected.insert(entries[cursor].name);
    }

    if (!pendingSelectName.empty()) {
        for (size_t i = 0; i < entries.size(); ++i) {
            if (entries[i].name == pendingSelectName) {
                selectOnly((int)i);
                break;
            }
        }
        pendingSelectName.clear();
    }

    ensureVisible();
    if (warnPermission)
        permissionDeniedDialog(deniedPath);
    return true;
}

void App::ensureVisible() {
    if (entries.empty() || visibleRows <= 0) {
        if (entries.empty())
            scroll = 0;
        return;
    }
    if (cursor < scroll)
        scroll = cursor;
    if (cursor >= scroll + visibleRows)
        scroll = cursor - visibleRows + 1;
    int maxScroll = std::max(0, (int)entries.size() - visibleRows);
    scroll = std::clamp(scroll, 0, maxScroll);
}

void App::navigate(const fs::path& p, bool addHistory) {
    std::error_code ec;
    fs::path abs = fs::absolute(p, ec);
    if (ec) {
        ec.clear();
        abs = p;
    }

    if (addHistory && !history.empty() && abs == history[histPos])
        return;

    dirPrevPath = current;
    dirPrevHistory = history;
    dirPrevHistPos = histPos;
    dirPrevCursor = cursor;
    dirPrevScroll = scroll;
    dirPrevAnchor = anchor;
    dirPrevSelected = selected;
    pendingRestoreOnFailure = true;
    pendingSelectName.clear();
    current = abs;
    if (addHistory) {
        history.resize((size_t)histPos + 1);
        history.push_back(current);
        histPos = (int)history.size() - 1;
    }
    searchQuery.clear();
    searchEditing = false;
    searchCursor = 0;
    searchActive = false;
    searchBuf.clear();
    entries = allEntries;
    selected.clear();
    cursor = 0;
    scroll = 0;
    anchor = 0;
    statusMessage.clear();
    refresh();
}

void App::goBack() {
    if (histPos > 0) {
        histPos--;
        current = history[histPos];
        selected.clear();
        cursor = 0;
        scroll = 0;
        anchor = 0;
        pendingSelectName.clear();
        searchQuery.clear();
        searchEditing = false;
        searchCursor = 0;
        searchActive = false;
        searchBuf.clear();
        entries = allEntries;
        statusMessage.clear();
        refresh();
    }
}

void App::goForward() {
    if (histPos + 1 < (int)history.size()) {
        histPos++;
        current = history[histPos];
        selected.clear();
        cursor = 0;
        scroll = 0;
        anchor = 0;
        pendingSelectName.clear();
        searchQuery.clear();
        searchEditing = false;
        searchCursor = 0;
        searchActive = false;
        searchBuf.clear();
        entries = allEntries;
        statusMessage.clear();
        refresh();
    }
}

void App::goUp() {
    fs::path par = current.parent_path();
    if (par.empty() || par == current)
        return;
    navigate(par);
}

void App::selectOnly(int idx) {
    if (entries.empty())
        return;
    idx = std::clamp(idx, 0, (int)entries.size() - 1);
    cursor = idx;
    anchor = idx;
    selected.clear();
    selected.insert(entries[idx].name);
    ensureVisible();
}

void App::expandTo(int idx) {
    if (entries.empty())
        return;
    idx = std::clamp(idx, 0, (int)entries.size() - 1);
    if (anchor < 0 || anchor >= (int)entries.size())
        anchor = cursor;
    int a = std::min(anchor, idx);
    int b = std::max(anchor, idx);
    selected.clear();
    for (int i = a; i <= b; ++i)
        selected.insert(entries[i].name);
    cursor = idx;
    ensureVisible();
}

void App::toggleIdx(int idx) {
    if (entries.empty())
        return;
    idx = std::clamp(idx, 0, (int)entries.size() - 1);
    cursor = idx;
    anchor = idx;
    const std::string& nm = entries[idx].name;
    if (selected.count(nm))
        selected.erase(nm);
    else
        selected.insert(nm);
    ensureVisible();
}

void App::selectAll() {
    if (entries.empty())
        return;
    selected.clear();
    for (const auto& e : entries)
        selected.insert(e.name);
    setStatus(i18n::tf(i18n::Key::SelectAllDone, entries.size(),
                       i18n::itemWord(entries.size()).c_str()));
}

void App::moveCursor(int delta) {
    if (entries.empty())
        return;
    int ni = std::clamp(cursor + delta, 0, (int)entries.size() - 1);
    selectOnly(ni);
}

std::string App::currentName() const {
    if (cursor >= 0 && cursor < (int)entries.size())
        return entries[cursor].name;
    return "";
}

std::vector<fs::path> App::selectionPaths() const {
    std::vector<fs::path> out;
    for (const auto& e : entries) {
        if (selected.count(e.name))
            out.push_back(e.path);
    }
    if (out.empty() && cursor >= 0 && cursor < (int)entries.size())
        out.push_back(entries[cursor].path);
    return out;
}

void App::openCurrent() {
    if (entries.empty() || cursor < 0 || cursor >= (int)entries.size())
        return;
    Entry e = entries[cursor];
    if (e.isDir)
        navigate(e.path);
    else
        openExternal(e.path);
}

void App::openExternal(const fs::path& p) {
    bool executable = plat::isExecutable(p);
    bool suspend = plat::openNeedsSuspend();

    if (suspend) {
        def_prog_mode();
        disableMouseMotion();
        endwin();
    }

    plat::OpenOutcome outcome = plat::openExternal(p, current, executable);

    if (suspend) {
        reset_prog_mode();
        ::refresh();
        mousemask(ALL_MOUSE_EVENTS | REPORT_MOUSE_POSITION, nullptr);
        enableMouseMotion();
    }

    setStatus(outcome.message);
    refresh();
}

bool App::inTrash() const {
    return !trashFiles.empty() && samePathFast(current, trashFiles);
}

std::string App::displayName(const fs::path& p) const {
    if (!trashFiles.empty() && samePathFast(p, trashFiles))
        return i18n::tr(i18n::Key::Trash);
    std::string name = plat::pathToUtf8(p.filename());
    return name.empty() ? plat::rootLabel(p) : name;
}

std::string App::uniqueTrashName(const std::string& filename) const {
    return uniqueTrashNameIn(trashFiles, trashInfo, filename);
}

void App::moveToTrash(const std::vector<fs::path>& items) {
    if (items.empty())
        return;
    fs::path files = trashFiles;
    fs::path info = trashInfo;
    std::string title = i18n::tr(i18n::Key::MoveToTrashTitle);
    TaskJob job;
    job.kind = TaskKind::MoveToTrash;
    job.title = title;
    job.items = items;
    job.filesDir = files;
    job.infoDir = info;
    taskManager.startJob(TaskKind::MoveToTrash, title, job);
    setStatus(i18n::tf(i18n::Key::TaskStarted, title.c_str()));
}

void App::trashDeleteSelection(const std::vector<fs::path>& items) {
    if (items.empty())
        return;
    fs::path info = trashInfo;
    std::string title = i18n::tr(i18n::Key::PermanentDelete);
    TaskJob job;
    job.kind = TaskKind::PermanentDelete;
    job.title = title;
    job.items = items;
    job.infoDir = info;
    taskManager.startJob(TaskKind::PermanentDelete, title, job);
    setStatus(i18n::tf(i18n::Key::TaskStarted, title.c_str()));
}

void App::restoreSelection() {
    if (!inTrash())
        return;
    std::vector<fs::path> items = selectionPaths();
    if (items.empty()) {
        setStatus(i18n::tr(i18n::Key::NoRestore));
        return;
    }

    fs::path infoDir = trashInfo;
    fs::path home = plat::homeDir();
    std::string title = i18n::tr(i18n::Key::Restore);
    TaskJob job;
    job.kind = TaskKind::Restore;
    job.title = title;
    job.items = items;
    job.infoDir = infoDir;
    job.homeDir = home;
    taskManager.startJob(TaskKind::Restore, title, job);
    setStatus(i18n::tf(i18n::Key::TaskStarted, title.c_str()));
}

void App::emptyTrash() {
    if (!inTrash())
        return;
    if (!confirmDialog(i18n::tr(i18n::Key::EmptyTrash),
                       i18n::tr(i18n::Key::EmptyTrashConfirm)))
        return;

    fs::path files = trashFiles;
    fs::path info = trashInfo;
    std::string title = i18n::tr(i18n::Key::EmptyTrash);
    TaskJob job;
    job.kind = TaskKind::EmptyTrash;
    job.title = title;
    job.filesDir = files;
    job.infoDir = info;
    taskManager.startJob(TaskKind::EmptyTrash, title, job);
    setStatus(i18n::tf(i18n::Key::TaskStarted, title.c_str()));
}

void App::copySel(bool cut) {
    if (inTrash()) {
        setStatus(i18n::tr(i18n::Key::TrashNoCopy));
        return;
    }
    std::vector<fs::path> items = selectionPaths();
    if (items.empty()) {
        setStatus(i18n::tr(i18n::Key::NoSelection));
        return;
    }
    clipboard = items;
    clipboardCut = cut;
    setStatus(i18n::tf(cut ? i18n::Key::CutDone : i18n::Key::Copied,
                       items.size(),
                       i18n::itemWord(items.size()).c_str()));
}

std::string App::uniqueName(const fs::path& dir, const std::string& base) const {
    return uniqueNameInDir(dir, base);
}

std::string App::uniqueCopyName(const fs::path& dir, const std::string& filename) const {
    return uniqueCopyNameInDir(dir, filename, i18n::tr(i18n::Key::CopySuffix));
}

void App::paste() {
    if (inTrash()) {
        setStatus(i18n::tr(i18n::Key::TrashNoPaste));
        return;
    }
    if (clipboard.empty()) {
        setStatus(i18n::tr(i18n::Key::ClipboardEmpty));
        return;
    }

    struct PastePlan {
        fs::path src;
        fs::path dst;
        bool replace = false;
    };

    fs::path target = current;
    bool cut = clipboardCut;
    std::string copySuffix = i18n::tr(i18n::Key::CopySuffix);
    std::vector<PastePlan> plan;
    std::set<std::string> reserved;
    std::size_t skipped = 0, failed = 0;

    for (const fs::path& src : clipboard) {
        std::error_code ec;
        if (!fs::exists(src, ec)) {
            failed++;
            continue;
        }
        fs::path dst = target / src.filename();

        if (cut && samePath(src.parent_path(), target)) {
            skipped++;
            continue;
        }
        if (fs::is_directory(src, ec) && isSubPath(target, src)) {
            failed++;
            continue;
        }

        bool replace = false;
        if (samePath(src, dst) || reserved.count(plat::pathToUtf8(dst))) {
            dst = plat::joinPath(
                target,
                uniqueCopyNameInDir(target, plat::pathToUtf8(src.filename()),
                                    copySuffix, &reserved));
        } else if (fs::exists(dst, ec)) {
            std::string msg = i18n::tf(
                i18n::Key::ReplaceConfirm,
                sanitize(plat::pathToUtf8(src.filename())).c_str());
            if (!confirmDialog(i18n::tr(i18n::Key::ConfirmReplaceTitle), msg)) {
                skipped++;
                continue;
            }
            replace = true;
        }
        reserved.insert(plat::pathToUtf8(dst));
        plan.push_back({src, dst, replace});
    }

    if (plan.empty()) {
        if (cut)
            clipboard.clear();
        refresh();
        if (failed > 0) {
            infoDialog(i18n::tr(i18n::Key::Paste),
                       {i18n::tr(i18n::Key::PasteCompleted),
                        i18n::tf(i18n::Key::SuccessCount, (std::size_t)0),
                        i18n::tf(i18n::Key::SkippedCount, skipped),
                        i18n::tf(i18n::Key::FailedCount, failed)});
        } else {
            std::string msg = i18n::tf(i18n::Key::PasteDoneStatus,
                                       (std::size_t)0,
                                       i18n::itemWord(0).c_str());
            if (skipped > 0)
                msg += i18n::tf(i18n::Key::PasteSkipped, skipped);
            setStatus(msg);
        }
        return;
    }

    std::string title = i18n::tr(i18n::Key::Paste);
    TaskJob job;
    job.kind = TaskKind::Paste;
    job.title = title;
    job.cut = cut;
    job.skipped = skipped;
    job.failed = failed;
    for (const PastePlan& item : plan)
        job.plan.push_back({item.src, item.dst, item.replace});
    taskManager.startJob(TaskKind::Paste, title, job);

    if (cut)
        clipboard.clear();
    setStatus(i18n::tf(i18n::Key::TaskStarted, title.c_str()));
}

void App::deleteSelection() {
    std::vector<fs::path> items = selectionPaths();
    if (items.empty()) {
        setStatus(i18n::tr(i18n::Key::NoDeletable));
        return;
    }
    if (inTrash()) {
        std::string msg = i18n::tf(
            i18n::Key::PermanentDeleteConfirm, items.size(),
            i18n::itemWord(items.size()).c_str());
        if (!confirmDialog(i18n::tr(i18n::Key::PermanentDelete), msg))
            return;
        trashDeleteSelection(items);
        return;
    }

    std::string msg = i18n::tf(i18n::Key::MoveToTrashConfirm, items.size(),
                               i18n::itemWord(items.size()).c_str());
    if (!confirmDialog(i18n::tr(i18n::Key::MoveToTrashTitle), msg))
        return;
    moveToTrash(items);
}

void App::newFolder() {
    if (inTrash()) {
        setStatus(i18n::tr(i18n::Key::TrashNoNewFolder));
        return;
    }
    std::string name = uniqueName(current, i18n::tr(i18n::Key::NewFolder));
    if (!inputDialog(i18n::tr(i18n::Key::NewFolder),
                     i18n::tr(i18n::Key::FolderName), name))
        return;
    if (!plat::validFileName(name)) {
        infoDialog(i18n::tr(i18n::Key::NewFolder),
                   {i18n::tr(i18n::Key::InvalidName)});
        return;
    }
    fs::path p = plat::joinPath(current, name);
    std::error_code ec;
    if (fs::exists(p, ec)) {
        infoDialog(i18n::tr(i18n::Key::NewFolder),
                   {i18n::tr(i18n::Key::NameExists)});
        return;
    }
    if (!fs::create_directory(p, ec)) {
        infoDialog(i18n::tr(i18n::Key::NewFolder),
                   {i18n::tf(i18n::Key::CreateFailed,
                             sanitize(ec.message()).c_str())});
        return;
    }
    pendingSelectName = name;
    refresh();
    setStatus(i18n::tf(i18n::Key::CreatedFolder, sanitize(name).c_str()));
}

void App::renameCurrent() {
    if (inTrash()) {
        setStatus(i18n::tr(i18n::Key::TrashNoRename));
        return;
    }
    if (entries.empty() || cursor < 0 || cursor >= (int)entries.size())
        return;
    Entry e = entries[cursor];
    std::string name = e.name;
    if (!inputDialog(i18n::tr(i18n::Key::Rename),
                     i18n::tr(i18n::Key::NewName), name))
        return;
    if (!plat::validFileName(name)) {
        infoDialog(i18n::tr(i18n::Key::Rename),
                   {i18n::tr(i18n::Key::InvalidName)});
        return;
    }
    if (name == e.name)
        return;
    fs::path dst = plat::joinPath(e.path.parent_path(), name);
    std::error_code ec;
    if (fs::exists(dst, ec)) {
        infoDialog(i18n::tr(i18n::Key::Rename),
                   {i18n::tr(i18n::Key::NameExists)});
        return;
    }
    fs::rename(e.path, dst, ec);
    if (ec) {
        infoDialog(i18n::tr(i18n::Key::Rename),
                   {i18n::tf(i18n::Key::RenameFailed,
                             sanitize(ec.message()).c_str())});
        return;
    }
    pendingSelectName = name;
    refresh();
    setStatus(i18n::tf(i18n::Key::Renamed, sanitize(name).c_str()));
}

void App::showProperties() {
    if (entries.empty() || cursor < 0 || cursor >= (int)entries.size())
        return;
    const Entry& e = entries[cursor];
    std::vector<std::string> lines;
    lines.push_back(i18n::tf(i18n::Key::PropertiesName, sanitize(e.name).c_str()));
    lines.push_back(i18n::tf(i18n::Key::PropertiesLocation,
                             sanitize(plat::pathToUtf8(current)).c_str()));
    lines.push_back(i18n::tf(i18n::Key::PropertiesType, e.type.c_str()));
    std::string sizeText = e.isDir ? std::string("—") : humanSize(e.size);
    lines.push_back(i18n::tf(i18n::Key::PropertiesSize, sizeText.c_str()));
    lines.push_back(i18n::tf(i18n::Key::PropertiesModified,
                             formatTime(e.mtime).c_str()));
    lines.push_back(i18n::tf(i18n::Key::PropertiesFullPath,
                             sanitize(plat::pathToUtf8(e.path)).c_str()));
    infoDialog(i18n::tr(i18n::Key::Properties), lines);
}

void App::showAbout() {
    infoDialog(i18n::tr(i18n::Key::About), {
        i18n::tr(i18n::Key::AboutLine1),
        i18n::tr(i18n::Key::AboutLine2),
        i18n::tr(i18n::Key::AboutLine3),
        i18n::tr(i18n::Key::AboutLine4),
    });
    draw();
}

void App::showHelp() {
    infoDialog(i18n::tr(i18n::Key::Help), {
        i18n::tr(i18n::Key::HelpLine1),
        i18n::tr(i18n::Key::HelpLine2),
        i18n::tr(i18n::Key::HelpLine3),
        i18n::tr(i18n::Key::HelpLine4),
        i18n::tr(i18n::Key::HelpLine5),
        i18n::tr(i18n::Key::HelpLine6),
        i18n::tr(i18n::Key::HelpLine7),
        i18n::tr(i18n::Key::HelpLine8),
        i18n::tr(i18n::Key::HelpLine9),
        i18n::tr(i18n::Key::HelpLine10),
        i18n::tr(i18n::Key::HelpLine11),
        i18n::tr(i18n::Key::HelpLine12),
        i18n::tr(i18n::Key::HelpLine13),
        i18n::tr(i18n::Key::HelpLine14),
    });
    draw();
}

int App::popupChoice(const std::vector<std::string>& options, int current,
                     int px, int py) {
    if (COLS < 12 || LINES < 6 || options.empty())
        return -1;

    int maxCols = 10;
    for (const auto& option : options)
        maxCols = std::max(maxCols, utf8Cols(option) + 2);
    int w = std::min(COLS - 2, maxCols + 6);
    int total = (int)options.size();
    int h = std::min(total + 2, LINES - 2);
    int n = h - 2;
    int x = std::clamp(px, 0, std::max(0, COLS - w));
    int y = std::clamp(py, 0, std::max(0, LINES - h));

    WINDOW* win = newwin(h, w, y, x);
    if (!win)
        return -1;
    keypad(win, TRUE);
    WindowAnimator fx(win, y, x, w, h, animations, true);

    int focus = std::clamp(current, 0, total - 1);
    int top = 0;
    auto clampView = [&]() {
        if (focus < top)
            top = focus;
        if (focus >= top + n)
            top = focus - n + 1;
        top = std::clamp(top, 0, std::max(0, total - n));
    };
    clampView();

    int ret = -1;
    bool close = false;
    int mouseY = -1, mouseX = -1;
    bool mouseValid = false;

    while (ret < 0 && !close) {
        werase(win);
        box(win, 0, 0);
        int hoverAi = -1;
        if (mouseValid && mouseY >= 1 && mouseY <= n && mouseX >= 1 &&
            mouseX < w - 1) {
            int idx = top + (mouseY - 1);
            if (idx >= 0 && idx < total)
                hoverAi = idx;
        }
        for (int i = 0; i < n; ++i) {
            int ai = top + i;
            if (ai >= total)
                break;
            chtype attr = 0;
            if (ai == focus)
                attr = (hoverAi == ai ? attrSelHover : attrSel) | A_BOLD;
            else if (hoverAi == ai)
                attr = attrHover | A_BOLD;
            if (hoverAi == ai || ai == focus)
                wput(win, 1 + i, 1, w - 2, "", attr);
            std::string text = (ai == current ? "✓ " : "  ") + options[ai];
            wput(win, 1 + i, 1, w - 2, text, attr);
        }
        if (top > 0)
            mvwaddch(win, 1, w - 2, ACS_UARROW);
        if (top + n < total)
            mvwaddch(win, h - 2, w - 2, ACS_DARROW);
        fx.present();

        wint_t wc = 0;
        int r = wget_wch(win, &wc);
        if (r == ERR)
            break;
        if (r == KEY_CODE_YES) {
            if (wc == KEY_MOUSE) {
                MEVENT ev;
                if (getmouse(&ev) == OK) {
                    if (ev.bstate & REPORT_MOUSE_POSITION) {
                        mouseValid = true;
                        mouseY = ev.y - y;
                        mouseX = ev.x - x;
                    } else if (ev.bstate &
                               (BUTTON1_PRESSED | BUTTON1_CLICKED |
                                BUTTON1_DOUBLE_CLICKED)) {
                        int ly = ev.y - y;
                        int lx = ev.x - x;
                        if (ly >= 1 && ly <= n && lx >= 1 && lx < w - 1) {
                            int idx = top + (ly - 1);
                            if (idx >= 0 && idx < total)
                                ret = idx;
                            else
                                close = true;
                        } else {
                            close = true;
                        }
                    }
                }
            } else if (wc == KEY_UP || wc == KEY_DOWN) {
                int dir = (wc == KEY_UP) ? -1 : 1;
                focus = (focus + dir + total) % total;
                clampView();
            } else if (wc == KEY_HOME) {
                focus = 0;
                top = 0;
            } else if (wc == KEY_END) {
                focus = total - 1;
                top = std::max(0, total - n);
            } else if (wc == KEY_ENTER) {
                ret = focus;
            } else if (wc == KEY_RESIZE) {
                close = true;
            }
        } else {
            if (wc == 27) {
                close = true;
            } else if (wc == '\n' || wc == '\r') {
                ret = focus;
            }
        }
    }

    fx.close();
    delwin(win);
    return ret;
}

void App::showSettings() {
    draw();
    if (COLS < 50 || LINES < 18) {
        infoDialog(i18n::tr(i18n::Key::Settings),
                   {i18n::tr(i18n::Key::TerminalTooSmall)});
        return;
    }

    int w = std::min(COLS - 4, 72);
    int h = 18;
    int y = (LINES - h) / 2;
    int x = (COLS - w) / 2;
    int rowY[6] = {2, 4, 6, 8, 10, 12};
    int valX = 2 + std::min(34, w / 2);
    int valW = w - valX - 3;
    int hintY = 14;
    int closeY = 16;
    int closeW = dlgButtonW(i18n::tr(i18n::Key::Close));
    int closeX = (w - closeW) / 2;

    WINDOW* win = newwin(h, w, y, x);
    if (!win)
        return;
    keypad(win, TRUE);
    WindowAnimator fx(win, y, x, w, h, animations);

    int focus = 0;
    bool close = false;
    int mouseY = -1, mouseX = -1;
    bool mouseValid = false;

    auto applyLanguage = [&](i18n::Lang lang) {
        if (lang == i18n::language())
            return;
        i18n::setLanguage(lang);
        rebuildQuickItems();
        refresh();
        if (saveSettings())
            setStatus(i18n::tr(i18n::Key::LanguageChanged));
        draw();
    };

    auto toggleHighContrast = [&]() {
        highContrast = !highContrast;
        applyTheme();
        saveSettings();
        draw();
    };

    auto toggleAnimations = [&]() {
        animations = !animations;
        if (!animations)
            stopAnimations();
        saveSettings();
        draw();
    };

    auto openChoice = [&](int row) {
        std::vector<std::string> options;
        int current = 0;
        if (row == 0) {
            for (int i = 0; i < 4; ++i)
                options.push_back(i18n::languageName(static_cast<i18n::Lang>(i)));
            current = static_cast<int>(i18n::language());
        } else {
            options = {i18n::tr(i18n::Key::ThemeDark),
                       i18n::tr(i18n::Key::ThemeLight),
                       i18n::tr(i18n::Key::ThemeClassic)};
            current = static_cast<int>(theme);
        }
        int choice = popupChoice(options, current, x + valX,
                                 y + rowY[row] + 1);
        if (choice < 0)
            return;
        if (row == 0) {
            if (choice != (int)i18n::language())
                applyLanguage(static_cast<i18n::Lang>(choice));
        } else {
            Theme selected = static_cast<Theme>(choice);
            if (selected != theme) {
                theme = selected;
                applyTheme();
                saveSettings();
                draw();
            }
        }
    };

    while (!close) {
        werase(win);
        box(win, 0, 0);
        wattron(win, A_BOLD);
        mvwaddstr(win, 0, 2,
                  (" " + i18n::tr(i18n::Key::Settings) + " ").c_str());
        wattroff(win, A_BOLD);

        int hoverRow = -1;
        if (mouseValid) {
            for (int i = 0; i < 6; ++i) {
                if (mouseY == rowY[i] && mouseX >= 2 && mouseX < w - 2) {
                    hoverRow = i;
                    break;
                }
            }
        }

        std::string labels[6] = {
            i18n::tr(i18n::Key::Language),
            i18n::tr(i18n::Key::Theme),
            i18n::tr(i18n::Key::HighContrast),
            i18n::tr(i18n::Key::Animations),
            i18n::tr(i18n::Key::Help),
            i18n::tr(i18n::Key::About),
        };
        std::string values[6] = {
            std::string(i18n::languageName(i18n::language())) + " ▼",
            themeLabel() + " ▼",
            i18n::tr(highContrast ? i18n::Key::On : i18n::Key::Off),
            i18n::tr(animations ? i18n::Key::On : i18n::Key::Off),
            i18n::tr(i18n::Key::Open),
            i18n::tr(i18n::Key::Open),
        };

        for (int i = 0; i < 6; ++i) {
            bool focused = focus == i;
            chtype attr = focused
                              ? (hoverRow == i ? attrSelHover : attrSel) | A_BOLD
                              : (hoverRow == i ? attrHover | A_BOLD : 0);
            if (focused || hoverRow == i)
                wput(win, rowY[i], 2, w - 4, "", attr);
            wput(win, rowY[i], 2, std::max(1, valX - 3), labels[i],
                 attr | A_BOLD);
            std::string value = "[" + values[i] + "]";
            wput(win, rowY[i], valX, valW, value, attr);
        }

        wput(win, hintY, 2, w - 4, i18n::tr(i18n::Key::SettingsHint), A_DIM);
        bool hoverClose = mouseValid && mouseY == closeY &&
                          mouseX >= closeX && mouseX < closeX + closeW;
        drawDlgButton(win, closeY, closeX, i18n::tr(i18n::Key::Close),
                      focus == 6, hoverClose, attrHover, attrSelHover);
        fx.present();

        wint_t wc = 0;
        int r = wget_wch(win, &wc);
        if (r == ERR)
            break;
        if (r == KEY_CODE_YES) {
            if (wc == KEY_MOUSE) {
                MEVENT ev;
                if (getmouse(&ev) == OK) {
                    if (ev.bstate & REPORT_MOUSE_POSITION) {
                        mouseValid = true;
                        mouseY = ev.y - y;
                        mouseX = ev.x - x;
                    } else if (ev.bstate &
                               (BUTTON1_PRESSED | BUTTON1_CLICKED |
                                BUTTON1_DOUBLE_CLICKED)) {
                        int ly = ev.y - y;
                        int lx = ev.x - x;
                        if (ly == closeY && lx >= closeX &&
                            lx < closeX + closeW) {
                            close = true;
                        } else if (lx >= 2 && lx < w - 2) {
                            for (int i = 0; i < 6; ++i) {
                                if (ly == rowY[i]) {
                                    focus = i;
                                    if (i < 2)
                                        openChoice(i);
                                    else if (i == 2)
                                        toggleHighContrast();
                                    else if (i == 3)
                                        toggleAnimations();
                                    else if (i == 4)
                                        showHelp();
                                    else
                                        showAbout();
                                    break;
                                }
                            }
                        }
                    }
                }
            } else if (wc == KEY_UP) {
                focus = (focus + 6) % 7;
            } else if (wc == KEY_DOWN) {
                focus = (focus + 1) % 7;
            } else if (wc == KEY_HOME) {
                focus = 0;
            } else if (wc == KEY_END) {
                focus = 6;
            } else if (wc == KEY_ENTER) {
                if (focus < 2)
                    openChoice(focus);
                else if (focus == 2)
                    toggleHighContrast();
                else if (focus == 3)
                    toggleAnimations();
                else if (focus == 4)
                    showHelp();
                else if (focus == 5)
                    showAbout();
                else
                    close = true;
            } else if (wc == KEY_RESIZE) {
                close = true;
            }
        } else {
            if (wc == 27) {
                close = true;
            } else if (wc == '\n' || wc == '\r') {
                if (focus < 2)
                    openChoice(focus);
                else if (focus == 2)
                    toggleHighContrast();
                else if (focus == 3)
                    toggleAnimations();
                else if (focus == 4)
                    showHelp();
                else if (focus == 5)
                    showAbout();
                else
                    close = true;
            } else if (wc == ' ' && focus == 2) {
                toggleHighContrast();
            } else if (wc == ' ' && focus == 3) {
                toggleAnimations();
            }
        }
    }

    fx.close();
    delwin(win);
    draw();
}

std::string App::taskLine(const TaskInfo& task) const {
    static const char frames[] = "|/-\\";
    std::string prefix;
    if (task.state == TaskState::Running)
        prefix = std::string(1, frames[spinnerFrame % 4]) + " ";
    else if (task.state == TaskState::Failed || task.failed > 0)
        prefix = "! ";
    else
        prefix = "✓ ";

    std::string line = prefix + sanitize(task.title);
    if (task.total > 0)
        line += " " + i18n::tf(i18n::Key::TaskProgress, task.done, task.total);

    if (task.state == TaskState::Running) {
        line += " " + i18n::tr(i18n::Key::TaskRunning);
    } else if (task.state == TaskState::Failed) {
        line += " " + i18n::tr(i18n::Key::TaskFailed);
        if (!task.error.empty())
            line += " (" + sanitize(task.error) + ")";
    } else if (task.failed > 0) {
        line += " " + i18n::tr(i18n::Key::TaskWithErrors);
        line += " (" + i18n::tf(i18n::Key::TaskSummary, task.done,
                                task.skipped, task.failed) + ")";
    } else if (task.skipped > 0) {
        line += " " + i18n::tf(i18n::Key::TaskSummary, task.done,
                               task.skipped, task.failed);
    } else {
        line += " " + i18n::tr(i18n::Key::TaskDone);
    }
    return line;
}

bool App::pollTasks() {
    int running = taskManager.runningCount();
    bool dirty = false;
    if (running > 0) {
        spinnerFrame = (spinnerFrame + 1) % 4;
        dirty = true;
    }

    std::vector<TaskInfo> tasks = taskManager.snapshot();
    std::vector<std::string> completed;
    bool refreshNeeded = false;
    for (const TaskInfo& task : tasks) {
        if (task.state == TaskState::Running || notifiedTasks.count(task.id))
            continue;
        notifiedTasks.insert(task.id);
        refreshNeeded = true;
        if (task.state == TaskState::Failed) {
            completed.push_back(
                i18n::tf(i18n::Key::TaskFailedStatus, task.title.c_str()));
        } else if (task.failed > 0) {
            std::string msg =
                i18n::tf(i18n::Key::TaskFinished, task.title.c_str());
            msg += " ";
            msg += i18n::tf(i18n::Key::TaskSummary, task.done,
                            task.skipped, task.failed);
            completed.push_back(msg);
        } else {
            completed.push_back(
                i18n::tf(i18n::Key::TaskFinished, task.title.c_str()));
        }
    }

    if (refreshNeeded)
        refresh();
    if (!completed.empty()) {
        setStatus(completed.back());
        dirty = true;
    }
    if (taskManager.consumeRefresh())
        dirty = true;
    return dirty;
}

void App::showTaskCenter() {
    if (COLS < 40 || LINES < 10) {
        setStatus(i18n::tr(i18n::Key::TaskCenter));
        return;
    }

    draw();
    int w = std::min(COLS - 4, std::max(48, COLS * 3 / 4));
    int h = std::max(8, std::min(16, LINES - 4));
    int y = (LINES - h) / 2;
    int x = (COLS - w) / 2;
    WINDOW* win = newwin(h, w, y, x);
    if (!win)
        return;
    keypad(win, TRUE);
    WindowAnimator fx(win, y, x, w, h, animations);
    wtimeout(win, 100);

    std::string closeLabel = i18n::tr(i18n::Key::Close);
    int bw = dlgButtonW(closeLabel);
    int bx = std::max(2, (w - bw) / 2);
    int by = h - 2;
    int scroll = 0;
    bool close = false;
    bool hoverClose = false;

    while (!close) {
        std::vector<TaskInfo> tasks = taskManager.snapshot();
        int listY = 2;
        int listH = h - 4;
        int maxScroll = std::max(0, (int)tasks.size() - listH);
        scroll = std::clamp(scroll, 0, maxScroll);

        werase(win);
        box(win, 0, 0);
        wattron(win, A_BOLD);
        mvwaddstr(win, 0, 2,
                  (" " + i18n::tr(i18n::Key::TaskCenter) + " ").c_str());
        wattroff(win, A_BOLD);

        if (tasks.empty()) {
            wput(win, listY, 2, w - 4,
                 i18n::tr(i18n::Key::TasksEmpty), A_DIM);
        } else {
            for (int row = 0; row < listH; ++row) {
                int idx = scroll + row;
                if (idx >= (int)tasks.size())
                    break;
                const TaskInfo& task = tasks[(size_t)idx];
                chtype attr = A_DIM;
                if (task.state == TaskState::Running)
                    attr = attrTask;
                else if (task.state == TaskState::Failed || task.failed > 0)
                    attr = A_BOLD;
                wput(win, listY + row, 2, w - 4, taskLine(task), attr);
            }
        }

        drawDlgButton(win, by, bx, closeLabel, true, hoverClose,
                      attrHover, attrSelHover);
        fx.present();

        wint_t wc = 0;
        int r = wget_wch(win, &wc);
        if (r == ERR) {
            spinnerFrame = (spinnerFrame + 1) % 4;
            continue;
        }
        if (r == KEY_CODE_YES) {
            if (wc == KEY_MOUSE) {
                MEVENT ev;
                if (getmouse(&ev) == OK) {
                    int ly = ev.y - y;
                    int lx = ev.x - x;
                    if (ev.bstate & REPORT_MOUSE_POSITION) {
                        hoverClose = (ly == by && lx >= bx && lx < bx + bw);
                    } else if (ev.bstate & (BUTTON1_PRESSED | BUTTON1_CLICKED |
                                            BUTTON1_DOUBLE_CLICKED)) {
                        if (ly == by && lx >= bx && lx < bx + bw)
                            close = true;
                    } else if (ev.bstate & (BUTTON4_PRESSED | BUTTON4_CLICKED)) {
                        scroll--;
                    } else if (ev.bstate & (BUTTON5_PRESSED | BUTTON5_CLICKED)) {
                        scroll++;
                    }
                }
            } else if (wc == KEY_UP) {
                scroll--;
            } else if (wc == KEY_DOWN) {
                scroll++;
            } else if (wc == KEY_PPAGE) {
                scroll -= std::max(1, listH - 1);
            } else if (wc == KEY_NPAGE) {
                scroll += std::max(1, listH - 1);
            } else if (wc == KEY_HOME) {
                scroll = 0;
            } else if (wc == KEY_END) {
                scroll = maxScroll;
            } else if (wc == KEY_ENTER) {
                close = true;
            } else if (wc == KEY_RESIZE) {
                close = true;
            }
        } else {
            if (wc == 27 || wc == '\n' || wc == '\r' || wc == 'q' ||
                wc == 'Q')
                close = true;
        }
    }

    fx.close();
    delwin(win);
    pollTasks();
}

void App::handleMouse() {
    computeLayout();
    if (COLS < 40 || LINES < 10)
        return;
    MEVENT ev;
    if (getmouse(&ev) != OK)
        return;
    int x = ev.x;
    int y = ev.y;
    int oldSig = mouseValid ? hoverSignature(mouseX, mouseY) : 0;
    mouseX = x;
    mouseY = y;
    mouseValid = true;
    bool hoverChanged = (oldSig != hoverSignature(x, y));
    int sbX = activeScrollbarX();
    bool inScrollArea = scrollbarVisible && y >= rowsTop && y <= rowsBottom &&
                        x >= sbX && x < listX + listW;

    bool leftRelease = (ev.bstate & (BUTTON1_RELEASED | BUTTON1_CLICKED |
                                     BUTTON1_DOUBLE_CLICKED)) != 0;
    if (leftRelease && tabDragId >= 0) {
        int id = tabDragId;
        bool moved = tabDragMoved ||
                     std::abs(x - tabDragStartX) + std::abs(y - tabDragStartY) >= 2;
        int dropPane = paneAt(x, y);
        DropDir dropDir = DropDir::Bottom;
        if (dropPane >= 0)
            dropDir = dropDirFor(panes[dropPane].rect, x, y);
        tabDragId = -1;
        tabDragMoved = false;
        leftButtonDown = false;
        if (moved && dropPane >= 0) {
            openSplitFromTab(id, dropPane, dropDir);
            return;
        }
        if (moved)
            return;
        for (const auto& b : tabButtons) {
            if (b.id == id && b.r.contains(y, x)) {
                switchTab(id);
                return;
            }
        }
        return;
    }
    if (leftRelease) {
        leftButtonDown = false;
        if (scrollbarDragging) {
            scrollbarDragging = false;
            scrollbarHover = inScrollArea;
            return;
        }
        if (inScrollArea)
            return;
    }
    if (tabDragId >= 0 && leftButtonDown) {
        if (std::abs(x - tabDragStartX) + std::abs(y - tabDragStartY) >= 2)
            tabDragMoved = true;
        return;
    }
    if (ev.bstate & BUTTON1_PRESSED) {
        leftButtonDown = true;
        if (y == toolbarY) {
            bool overClose = false;
            for (const auto& b : tabCloseButtons) {
                if (b.r.contains(y, x)) {
                    overClose = true;
                    break;
                }
            }
            if (!overClose) {
                for (const auto& b : tabButtons) {
                    if (b.r.contains(y, x)) {
                        pathEditing = false;
                        searchEditing = false;
                        tabDragId = b.id;
                        tabDragStartX = x;
                        tabDragStartY = y;
                        tabDragMoved = false;
                        return;
                    }
                }
            }
        }
        if (splitShown) {
            for (int id = 1; id < (int)panes.size(); ++id) {
                if (panes[id].alive && panes[id].closeRect.w > 0 &&
                    panes[id].closeRect.contains(y, x)) {
                    leftButtonDown = false;
                    pathEditing = false;
                    searchEditing = false;
                    closePane(id);
                    return;
                }
            }
            int target = paneAt(x, y);
            if (target >= 0 && target != activePane) {
                leftButtonDown = false;
                activatePane(target);
                return;
            }
        }
    }

    if (leftButtonDown && inScrollArea) {
        if (!scrollbarDragging) {
            scrollbarDragging = true;
            scrollbarHover = true;
            if (scrollThumbRect.h > 0 && scrollThumbRect.contains(y, x)) {
                scrollbarDragOffset = y - scrollThumbRect.y;
            } else {
                scrollbarDragOffset = std::max(0, scrollThumbRect.h / 2);
                scrollToMouse(y);
            }
        } else {
            int oldScroll = scroll;
            scrollToMouse(y);
            if (scroll == oldScroll)
                skipDraw = true;
        }
        return;
    }
    if (scrollbarDragging) {
        int oldScroll = scroll;
        scrollToMouse(y);
        if (scroll == oldScroll)
            skipDraw = true;
        return;
    }

    if (ev.bstate & REPORT_MOUSE_POSITION) {
        scrollbarHover = inScrollArea;
        if (!hoverChanged)
            skipDraw = true;
        return;
    }

    bool wheelActive = y >= headerY && y <= rowsBottom;
    if (splitShown && activePane >= 0 && activePane < (int)panes.size() &&
        !panes[activePane].rect.contains(y, x))
        wheelActive = false;
    if (ev.bstate & (BUTTON4_PRESSED | BUTTON4_CLICKED)) {
        if (wheelActive) {
            scroll -= 3;
            int maxScroll = std::max(0, (int)entries.size() - visibleRows);
            scroll = std::clamp(scroll, 0, maxScroll);
        }
        return;
    }
    if (ev.bstate & (BUTTON5_PRESSED | BUTTON5_CLICKED)) {
        if (wheelActive) {
            scroll += 3;
            int maxScroll = std::max(0, (int)entries.size() - visibleRows);
            scroll = std::clamp(scroll, 0, maxScroll);
        }
        return;
    }

    bool middle = (ev.bstate & (BUTTON2_PRESSED | BUTTON2_CLICKED)) != 0;
    if (middle) {
        if (y == toolbarY) {
            for (const auto& b : tabButtons) {
                if (b.r.contains(y, x)) {
                    closeTab(b.id);
                    return;
                }
            }
        }
        return;
    }

    auto now = std::chrono::steady_clock::now();
    bool leftPress = (ev.bstate & BUTTON1_PRESSED) != 0;
    bool leftClick = (ev.bstate & (BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED)) != 0;
    bool rightPress = (ev.bstate & BUTTON3_PRESSED) != 0;
    bool rightClick = (ev.bstate & BUTTON3_CLICKED) != 0;

    bool left = leftPress;
    if (!left && leftClick && now - lastClickTime > std::chrono::milliseconds(500))
        left = true;
    bool right = rightPress;
    if (!right && rightClick && now - lastRightTime > std::chrono::milliseconds(500))
        right = true;

    bool dbl = false;
    if (left) {
        dbl = (now - lastClickTime <= std::chrono::milliseconds(400)) &&
              x == lastClickX && y == lastClickY;
        lastClickTime = now;
        lastClickX = x;
        lastClickY = y;
    }
    if (right)
        lastRightTime = now;
    if (!left && !right)
        return;

    if (minimizeAppRect.contains(y, x)) {
        if (left)
            shelveSession();
        return;
    }

    if ((left || right) && closeAppRect.contains(y, x)) {
        shouldQuit = true;
        return;
    }

    if (left && taskButtonRect.contains(y, x)) {
        showTaskCenter();
        return;
    }

    if (right && splitShown) {
        int target = paneAt(x, y);
        if (target >= 0 && target != activePane) {
            activatePane(target);
            return;
        }
    }

    if (left) {
        if (searchBoxRect.w > 0 && searchBoxRect.contains(y, x)) {
            pathEditing = false;
            if (!searchEditing)
                searchCursor = searchQuery.size();
            searchEditing = true;
            searchActive = false;
            statusMessage.clear();
            return;
        }
        if (pathEditing) {
            bool onPathField = y == addrY && x >= crumbAreaX &&
                               (searchBoxRect.w <= 0 || x < searchBoxRect.x);
            if (!onPathField)
                pathEditing = false;
        }
        if (searchEditing)
            searchEditing = false;
    } else if (right) {
        if (searchEditing)
            searchEditing = false;
        if (pathEditing)
            pathEditing = false;
    }

    if (left && y == toolbarY) {
        for (const auto& b : tabCloseButtons) {
            if (b.r.contains(y, x)) {
                closeTab(b.id);
                return;
            }
        }
        for (const auto& b : tabButtons) {
            if (b.r.contains(y, x)) {
                switchTab(b.id);
                return;
            }
        }
        if (newTabRect.contains(y, x)) {
            newTab();
            return;
        }
        return;
    }

    if (right && inScrollArea)
        return;

    if (right) {
        if (y >= rowsTop && y <= rowsBottom &&
            (!splitShown || (x >= listX && x < listX + listW))) {
            int idx = scroll + (y - rowsTop);
            if (idx >= 0 && idx < (int)entries.size()) {
                cursor = idx;
                if (!selected.count(entries[idx].name)) {
                    selected.clear();
                    selected.insert(entries[idx].name);
                    anchor = idx;
                }
                ensureVisible();
            }
        }
        showActionMenu(x, y);
        return;
    }

    for (const auto& b : toolbarButtons) {
        if (b.r.contains(y, x)) {
            doToolbar(b.id);
            return;
        }
    }
    for (size_t i = 0; i < crumbRects.size(); ++i) {
        if (crumbRects[i].contains(y, x) && i < crumbPaths.size()) {
            navigate(crumbPaths[i]);
            return;
        }
    }
    if (left && y == addrY && x >= crumbAreaX &&
        (searchBoxRect.w <= 0 || x < searchBoxRect.x)) {
        if (!pathEditing)
            startPathEdit();
        return;
    }
    for (size_t i = 0; i < sidebarRects.size(); ++i) {
        if (sidebarRects[i].contains(y, x) && i < sidebarIndex.size()) {
            navigate(quickItems[sidebarIndex[i]].path);
            return;
        }
    }
    if (headerNameR.contains(y, x)) {
        applySort(SortKey::Name);
        return;
    }
    if (headerDateR.contains(y, x)) {
        applySort(SortKey::Date);
        return;
    }
    if (headerTypeR.contains(y, x)) {
        applySort(SortKey::Type);
        return;
    }
    if (headerSizeR.contains(y, x)) {
        applySort(SortKey::Size);
        return;
    }

    if (y >= rowsTop && y <= rowsBottom &&
        (!splitShown || (x >= listX && x < listX + listW))) {
        int idx = scroll + (y - rowsTop);
        bool shift = (ev.bstate & BUTTON_SHIFT) != 0;
        bool ctrl = (ev.bstate & BUTTON_CTRL) != 0;
        if (idx >= 0 && idx < (int)entries.size()) {
            if (shift)
                expandTo(idx);
            else if (ctrl)
                toggleIdx(idx);
            else
                selectOnly(idx);
            if (dbl)
                openCurrent();
        } else {
            selected.clear();
        }
    }
}

void App::doToolbar(int id) {
    if (id == 1)
        goBack();
    else if (id == 2)
        goForward();
    else if (id == 3)
        goUp();
}

void App::executeCmd(Cmd cmd) {
    switch (cmd) {
    case CMD_OPEN:
        openCurrent();
        break;
    case CMD_NEWFOLDER:
        newFolder();
        break;
    case CMD_RENAME:
        renameCurrent();
        break;
    case CMD_DELETE:
        deleteSelection();
        break;
    case CMD_RESTORE:
        restoreSelection();
        break;
    case CMD_EMPTY_TRASH:
        emptyTrash();
        break;
    case CMD_COPY:
        copySel(false);
        break;
    case CMD_CUT:
        copySel(true);
        break;
    case CMD_PASTE:
        paste();
        break;
    case CMD_REFRESH:
        statusMessage.clear();
        refresh();
        break;
    case CMD_PROPERTIES:
        showProperties();
        break;
    case CMD_BACK:
        goBack();
        break;
    case CMD_FORWARD:
        goForward();
        break;
    case CMD_UP:
        goUp();
        break;
    case CMD_SELECTALL:
        selectAll();
        break;
    case CMD_TOGGLEHIDDEN:
        showHidden = !showHidden;
        refresh();
        setStatus(i18n::tr(showHidden ? i18n::Key::ShowHiddenStatus
                                     : i18n::Key::HideHiddenStatus));
        break;
    case CMD_TOGGLESIDEBAR:
        showSidebar = !showSidebar;
        statusMessage.clear();
        break;
    case CMD_SORT_NAME:
        applySort(SortKey::Name);
        break;
    case CMD_SORT_DATE:
        applySort(SortKey::Date);
        break;
    case CMD_SORT_TYPE:
        applySort(SortKey::Type);
        break;
    case CMD_SORT_SIZE:
        applySort(SortKey::Size);
        break;
    case CMD_SETTINGS:
        showSettings();
        break;
    case CMD_TASKS:
        showTaskCenter();
        break;
    case CMD_QUIT:
        shouldQuit = true;
        break;
    default:
        break;
    }
}

void App::showActionMenu(int px, int py) {
    computeLayout();
    bool has = !entries.empty();
    auto sortLabel = [&](i18n::Key key, SortKey k) {
        std::string s = i18n::tr(key);
        if (sortKey == k)
            s += sortAsc ? " ↑" : " ↓";
        return s;
    };
    bool trash = inTrash();
    std::vector<MenuItem> items;
    auto add = [&](Cmd cmd, const std::string& label, bool enabled, bool sep = false) {
        items.push_back({cmd, label, enabled, sep});
    };
    add(CMD_OPEN, i18n::tr(i18n::Key::Open), has);
    add(CMD_NONE, "", false, true);
    if (trash) {
        add(CMD_RESTORE, i18n::tr(i18n::Key::Restore), has);
        add(CMD_DELETE, i18n::tr(i18n::Key::PermanentDelete), has);
        add(CMD_EMPTY_TRASH, i18n::tr(i18n::Key::EmptyTrash), true);
        add(CMD_PROPERTIES, i18n::tr(i18n::Key::Properties), has);
        add(CMD_NONE, "", false, true);
        add(CMD_REFRESH, i18n::tr(i18n::Key::Refresh), true);
        add(CMD_SELECTALL, i18n::tr(i18n::Key::SelectAll), has);
        add(CMD_TOGGLEHIDDEN,
            i18n::tr(showHidden ? i18n::Key::HideHiddenMenu
                                : i18n::Key::ShowHiddenMenu),
            true);
        add(CMD_TOGGLESIDEBAR,
            i18n::tr(showSidebar ? i18n::Key::HideSidebar
                                 : i18n::Key::ShowSidebar),
            true);
    } else {
        add(CMD_COPY, i18n::tr(i18n::Key::Copy), has);
        add(CMD_CUT, i18n::tr(i18n::Key::Cut), has);
        add(CMD_PASTE, i18n::tr(i18n::Key::Paste), !clipboard.empty());
        add(CMD_RENAME, i18n::tr(i18n::Key::Rename), has);
        add(CMD_DELETE, i18n::tr(i18n::Key::Delete), has);
        add(CMD_PROPERTIES, i18n::tr(i18n::Key::Properties), has);
        add(CMD_NONE, "", false, true);
        add(CMD_NEWFOLDER, i18n::tr(i18n::Key::NewFolder), true);
        add(CMD_REFRESH, i18n::tr(i18n::Key::Refresh), true);
        add(CMD_SELECTALL, i18n::tr(i18n::Key::SelectAll), has);
        add(CMD_TOGGLEHIDDEN,
            i18n::tr(showHidden ? i18n::Key::HideHiddenMenu
                                : i18n::Key::ShowHiddenMenu),
            true);
        add(CMD_TOGGLESIDEBAR,
            i18n::tr(showSidebar ? i18n::Key::HideSidebar
                                 : i18n::Key::ShowSidebar),
            true);
    }
    add(CMD_NONE, "", false, true);
    add(CMD_BACK, i18n::tr(i18n::Key::Back), histPos > 0);
    add(CMD_FORWARD, i18n::tr(i18n::Key::Forward),
        histPos + 1 < (int)history.size());
    add(CMD_UP, i18n::tr(i18n::Key::Up), current != current.root_path());
    add(CMD_NONE, "", false, true);
    add(CMD_SORT_NAME, sortLabel(i18n::Key::SortByName, SortKey::Name), true);
    add(CMD_SORT_DATE, sortLabel(i18n::Key::SortByDate, SortKey::Date), true);
    add(CMD_SORT_TYPE, sortLabel(i18n::Key::SortByType, SortKey::Type), true);
    add(CMD_SORT_SIZE, sortLabel(i18n::Key::SortBySize, SortKey::Size), true);
    add(CMD_NONE, "", false, true);
    add(CMD_SETTINGS, i18n::tr(i18n::Key::Settings), true);
    add(CMD_TASKS, i18n::tr(i18n::Key::TaskCenter), true);
    add(CMD_QUIT, i18n::tr(i18n::Key::Quit), true);
    if (px < 0)
        px = listX + 2;
    if (py < 0)
        py = contentTop;
    Cmd c = popupMenu(items, px, py);
    if (c != CMD_NONE)
        executeCmd(c);
}

bool App::processKey(int k) {
    if (pathEditing) {
        switch (k) {
        case KEY_ENTER:
            commitPathInput();
            return false;
        case KEY_BACKSPACE:
            removeLastPathChar();
            return false;
        case KEY_DC:
            deleteForwardPathChar();
            return false;
        case KEY_LEFT:
            if (pathCursor > 0)
                pathCursor = prevUtf8Pos(pathInput, pathCursor);
            return false;
        case KEY_RIGHT:
            if (pathCursor < pathInput.size())
                pathCursor = nextUtf8Pos(pathInput, pathCursor);
            return false;
        case KEY_HOME:
            pathCursor = 0;
            return false;
        case KEY_END:
            pathCursor = pathInput.size();
            return false;
        case KEY_MOUSE:
            handleMouse();
            return false;
        case KEY_F(1):
            showHelp();
            return false;
        case '\t':
            requestPathCompletion();
            return false;
        default:
            return false;
        }
    }
    if (searchEditing) {
        switch (k) {
        case KEY_UP:
            moveCursor(-1);
            return false;
        case KEY_DOWN:
            moveCursor(1);
            return false;
        case KEY_LEFT:
            if (searchCursor > 0)
                searchCursor = prevUtf8Pos(searchQuery, searchCursor);
            return false;
        case KEY_RIGHT:
            if (searchCursor < searchQuery.size())
                searchCursor = nextUtf8Pos(searchQuery, searchCursor);
            return false;
        case KEY_PPAGE:
            moveCursor(-std::max(1, visibleRows - 1));
            return false;
        case KEY_NPAGE:
            moveCursor(std::max(1, visibleRows - 1));
            return false;
        case KEY_HOME:
            searchCursor = 0;
            return false;
        case KEY_END:
            searchCursor = searchQuery.size();
            return false;
        case KEY_ENTER:
            searchEditing = false;
            if (!entries.empty())
                openCurrent();
            return false;
        case KEY_BACKSPACE:
            removeLastSearchChar();
            return false;
        case KEY_DC:
            deleteForwardSearchChar();
            return false;
        case KEY_MOUSE:
            handleMouse();
            return false;
        case KEY_F(1):
            showHelp();
            return false;
        default:
            return false;
        }
    }
    switch (k) {
    case KEY_UP:
        moveCursor(-1);
        break;
    case KEY_DOWN:
        moveCursor(1);
        break;
    case KEY_PPAGE:
        moveCursor(-std::max(1, visibleRows - 1));
        break;
    case KEY_NPAGE:
        moveCursor(std::max(1, visibleRows - 1));
        break;
    case KEY_HOME:
        selectOnly(0);
        break;
    case KEY_END:
        selectOnly((int)entries.size() - 1);
        break;
    case KEY_ENTER:
        openCurrent();
        break;
    case KEY_BACKSPACE:
        goBack();
        break;
    case KEY_DC:
        deleteSelection();
        break;
    case KEY_F(1):
        showHelp();
        break;
    case KEY_F(2):
        renameCurrent();
        break;
    case KEY_F(4):
        showProperties();
        break;
    case KEY_F(5):
        statusMessage.clear();
        refresh();
        break;
    case KEY_F(7):
        newFolder();
        break;
    case KEY_F(9):
        showHidden = !showHidden;
        refresh();
        setStatus(i18n::tr(showHidden ? i18n::Key::ShowHiddenStatus
                                     : i18n::Key::HideHiddenStatus));
        break;
    case KEY_F(10):
        return true;
    case KEY_BTAB:
        if (tabs.size() > 1)
            switchTab((activeTab + (int)tabs.size() - 1) % (int)tabs.size());
        break;
    case KEY_MOUSE:
        handleMouse();
        break;
    default:
        break;
    }
    return false;
}

bool App::processChar(wint_t c) {
    if (pathEditing) {
        if (c == '\t') {
            requestPathCompletion();
            return false;
        }
        ++pathCompletionGeneration;
        if (c == 27) {
            pathEditing = false;
            statusMessage.clear();
        } else if (c == '\n' || c == '\r') {
            commitPathInput();
        } else if (c == 127 || c == 8) {
            removeLastPathChar();
        } else if (c == 21) {
            pathInput.clear();
            pathCursor = 0;
            statusMessage.clear();
        } else if (c >= 32) {
            std::string u = toUtf8((wchar_t)c);
            if (!u.empty() && utf8Cols(pathInput) < 1024) {
                pathInput.insert(pathCursor, u);
                pathCursor += u.size();
                statusMessage.clear();
            }
        }
        return false;
    }
    if (searchEditing) {
        if (c == 27) {
            clearSearch();
        } else if (c == '\n' || c == '\r') {
            searchEditing = false;
            if (!entries.empty())
                openCurrent();
        } else if (c == 127 || c == 8) {
            removeLastSearchChar();
        } else if (c == 21) {
            if (!searchQuery.empty() || searchCursor != 0) {
                searchQuery.clear();
                searchCursor = 0;
                updateSearchResults();
            }
        } else if (c >= 32) {
            std::string u = toUtf8((wchar_t)c);
            if (!u.empty() && utf8Cols(searchQuery) < 200) {
                searchQuery.insert(searchCursor, u);
                searchCursor += u.size();
                updateSearchResults();
            }
        }
        return false;
    }
    if (c == 3) {
        copySel(false);
    } else if (c == 24) {
        copySel(true);
    } else if (c == 22) {
        paste();
    } else if (c == 1) {
        selectAll();
    } else if (c == 21) {
        goUp();
    } else if (c == 2) {
        showSidebar = !showSidebar;
        statusMessage.clear();
    } else if (c == 12) {
        statusMessage.clear();
        refresh();
    } else if (c == 17) {
        return true;
    } else if (c == '\n' || c == '\r') {
        openCurrent();
    } else if (c == 127 || c == 8) {
        goBack();
    } else if (c == 27) {
        if (!searchQuery.empty())
            clearSearch();
        else {
            searchActive = false;
            searchBuf.clear();
            statusMessage.clear();
        }
    } else if (c == 6 || c == '/') {
        searchEditing = true;
        searchCursor = searchQuery.size();
        searchActive = false;
        statusMessage.clear();
    } else if (c == 20) {
        newTab();
    } else if (c == 23) {
        if (activePane != 0)
            closePane(activePane);
        else if (activeTab >= 0)
            closeTab(activeTab);
        else
            shouldQuit = true;
    } else if (c == '\t') {
        if (tabs.size() > 1)
            switchTab((activeTab + 1) % (int)tabs.size());
    } else if (c == 'a' || c == 'A') {
        auto now = std::chrono::steady_clock::now();
        bool typing = searchActive && now - searchTime <= std::chrono::milliseconds(1000);
        if (typing)
            typeSearch(c);
        else
            showActionMenu();
    } else if (c >= 32) {
        typeSearch(c);
    }
    return false;
}

void App::typeSearch(wint_t c) {
    if (entries.empty())
        return;
    std::string u = toUtf8((wchar_t)c);
    if (u.empty())
        return;
    auto now = std::chrono::steady_clock::now();
    if (!searchActive || now - searchTime > std::chrono::milliseconds(1000))
        searchBuf.clear();
    searchActive = true;
    searchTime = now;
    searchBuf += u;
    std::string key = asciiLower(searchBuf);
    for (size_t i = 0; i < entries.size(); ++i) {
        std::string nm = asciiLower(sanitize(entries[i].name));
        if (nm.rfind(key, 0) == 0) {
            selectOnly((int)i);
            return;
        }
    }
}

int App::showDialog(const std::string& title, const std::vector<std::string>& rawLines,
                    const std::vector<std::string>& buttons, int defaultIdx) {
    if (COLS < 34 || LINES < 8 || buttons.empty())
        return -1;

    int maxCols = 30;
    for (const auto& l : rawLines)
        maxCols = std::max(maxCols, utf8Cols(l));
    int buttonsW = 0;
    for (const auto& b : buttons)
        buttonsW += dlgButtonW(b) + 2;
    if (!buttons.empty())
        buttonsW -= 2;
    maxCols = std::max(maxCols, buttonsW + 4);
    maxCols = std::max(maxCols, utf8Cols(title) + 4);

    int w = std::min(COLS - 4, std::max(42, maxCols + 6));
    std::vector<std::string> lines;
    for (const auto& l : rawLines) {
        std::vector<std::string> parts = wrapText(l, w - 4);
        for (const auto& q : parts)
            lines.push_back(q);
    }
    if (lines.empty())
        lines.push_back("");

    int maxH = LINES - 2;
    if ((int)lines.size() + 4 > maxH) {
        int keep = std::max(1, maxH - 4);
        lines.resize((size_t)keep);
    }
    int h = (int)lines.size() + 4;
    if (h < 6)
        h = 6;
    int y = (LINES - h) / 2;
    int x = (COLS - w) / 2;

    WINDOW* win = newwin(h, w, y, x);
    if (!win)
        return -1;
    keypad(win, TRUE);
    WindowAnimator fx(win, y, x, w, h, animations);
    int focus = std::clamp(defaultIdx, 0, (int)buttons.size() - 1);
    int ret = -1;
    int mouseY = -1, mouseX = -1;
    bool mouseValid = false;

    while (ret < 0) {
        werase(win);
        box(win, 0, 0);
        wattron(win, A_BOLD);
        mvwaddstr(win, 0, 2, (" " + title + " ").c_str());
        wattroff(win, A_BOLD);
        for (size_t i = 0; i < lines.size(); ++i)
            wput(win, 2 + (int)i, 2, w - 4, lines[i], 0);

        int total = 0;
        for (const auto& b : buttons)
            total += dlgButtonW(b) + 2;
        total -= 2;
        int bx = std::max(2, (w - total) / 2);
        int by = h - 2;
        std::vector<int> bxs, bws;
        for (size_t i = 0; i < buttons.size(); ++i) {
            int bw = dlgButtonW(buttons[i]);
            bxs.push_back(bx);
            bws.push_back(bw);
            bx += bw + 2;
        }
        int hoverBtn = -1;
        if (mouseValid && mouseY == by) {
            for (size_t i = 0; i < buttons.size(); ++i) {
                if (mouseX >= bxs[i] && mouseX < bxs[i] + bws[i]) {
                    hoverBtn = (int)i;
                    break;
                }
            }
        }
        for (size_t i = 0; i < buttons.size(); ++i)
            drawDlgButton(win, by, bxs[i], buttons[i], (int)i == focus,
                          hoverBtn == (int)i, attrHover, attrSelHover);
        fx.present();

        wint_t wc = 0;
        int r = wget_wch(win, &wc);
        if (r == ERR)
            break;
        if (r == KEY_CODE_YES) {
            if (wc == KEY_MOUSE) {
                MEVENT ev;
                if (getmouse(&ev) == OK) {
                    if (ev.bstate & REPORT_MOUSE_POSITION) {
                        mouseValid = true;
                        mouseY = ev.y - y;
                        mouseX = ev.x - x;
                    } else if (ev.bstate & (BUTTON1_PRESSED | BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED)) {
                        int ly = ev.y - y;
                        int lx = ev.x - x;
                        for (size_t i = 0; i < buttons.size(); ++i) {
                            if (ly == by && lx >= bxs[i] && lx < bxs[i] + bws[i]) {
                                ret = (int)i;
                                break;
                            }
                        }
                    }
                }
            } else if (wc == KEY_LEFT) {
                focus = (focus + (int)buttons.size() - 1) % (int)buttons.size();
            } else if (wc == KEY_RIGHT) {
                focus = (focus + 1) % (int)buttons.size();
            } else if (wc == KEY_ENTER) {
                ret = focus;
            } else if (wc == KEY_RESIZE) {
                break;
            }
        } else {
            if (wc == 27) {
                break;
            } else if (wc == '\n' || wc == '\r') {
                ret = focus;
            } else if (wc == '\t') {
                focus = (focus + 1) % (int)buttons.size();
            } else if ((wc == 'y' || wc == 'Y') && buttons.size() == 2) {
                ret = 0;
            } else if ((wc == 'n' || wc == 'N') && buttons.size() == 2) {
                ret = 1;
            }
        }
    }

    fx.close();
    delwin(win);
    return ret;
}

bool App::confirmDialog(const std::string& title, const std::string& message) {
    return showDialog(title, {message},
                      {i18n::tr(i18n::Key::Yes), i18n::tr(i18n::Key::No)},
                      0) == 0;
}

void App::infoDialog(const std::string& title, const std::vector<std::string>& lines) {
    showDialog(title, lines, {i18n::tr(i18n::Key::Ok)}, 0);
}

void App::permissionDeniedDialog(const fs::path& p) {
    std::string path = plat::pathToUtf8(p);
    infoDialog(i18n::tr(i18n::Key::PermissionDeniedTitle),
               {i18n::tf(i18n::Key::PermissionDeniedMessage,
                         sanitize(path).c_str()),
                i18n::tr(i18n::Key::SudoHint)});
}

bool App::inputDialog(const std::string& title, const std::string& label, std::string& value) {
    if (COLS < 30 || LINES < 10)
        return false;

    int w = std::min(COLS - 4, std::max(34, std::max(50, utf8Cols(label) + 10)));
    int h = 8;
    int y = (LINES - h) / 2;
    int x = (COLS - w) / 2;

    WINDOW* win = newwin(h, w, y, x);
    if (!win)
        return false;
    keypad(win, TRUE);
    WindowAnimator fx(win, y, x, w, h, animations);

    std::string val = value;
    size_t pos = val.size();
    bool selAll = !val.empty();
    int fieldY = 3;
    int fieldX = 2;
    int fieldW = w - 4;
    std::string okLabel = i18n::tr(i18n::Key::Ok);
    std::string cancelLabel = i18n::tr(i18n::Key::Cancel);
    int bw1 = dlgButtonW(okLabel);
    int bw2 = dlgButtonW(cancelLabel);
    int total = bw1 + bw2 + 2;
    int bx = std::max(2, (w - total) / 2);
    int okX = bx;
    int noX = bx + bw1 + 2;
    int btnY = 6;
    bool ok = false;
    bool cancel = false;
    int mouseY = -1, mouseX = -1;
    bool mouseValid = false;

    while (!ok && !cancel) {
        werase(win);
        box(win, 0, 0);
        wattron(win, A_BOLD);
        mvwaddstr(win, 0, 2, (" " + title + " ").c_str());
        wattroff(win, A_BOLD);
        wput(win, 2, 2, w - 4, label, 0);
        wput(win, fieldY, fieldX, fieldW, "", 0);
        std::string shown = utf8Clip(val, fieldW);
        if (selAll && !val.empty()) {
            wattron(win, A_REVERSE);
            mvwaddstr(win, fieldY, fieldX, shown.c_str());
            wattroff(win, A_REVERSE);
        } else {
            mvwaddstr(win, fieldY, fieldX, shown.c_str());
            int cw = utf8Cols(val.substr(0, pos));
            if (cw >= fieldW)
                cw = fieldW - 1;
            if (cw >= 0)
                mvwaddch(win, fieldY, fieldX + cw, ' ' | A_REVERSE);
        }
        int hoverBtn = -1;
        if (mouseValid && mouseY == btnY) {
            if (mouseX >= okX && mouseX < okX + bw1)
                hoverBtn = 0;
            else if (mouseX >= noX && mouseX < noX + bw2)
                hoverBtn = 1;
        }
        drawDlgButton(win, btnY, okX, okLabel, true, hoverBtn == 0,
                      attrHover, attrSelHover);
        drawDlgButton(win, btnY, noX, cancelLabel, false, hoverBtn == 1,
                      attrHover, attrSelHover);
        fx.present();

        wint_t wc = 0;
        int r = wget_wch(win, &wc);
        if (r == ERR)
            break;
        if (r == KEY_CODE_YES) {
            if (wc == KEY_MOUSE) {
                MEVENT ev;
                if (getmouse(&ev) == OK) {
                    if (ev.bstate & REPORT_MOUSE_POSITION) {
                        mouseValid = true;
                        mouseY = ev.y - y;
                        mouseX = ev.x - x;
                    } else if (ev.bstate & (BUTTON1_PRESSED | BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED)) {
                        int ly = ev.y - y;
                        int lx = ev.x - x;
                        if (ly == fieldY && lx >= fieldX && lx < fieldX + fieldW) {
                            selAll = false;
                            int target = lx - fieldX;
                            size_t p2 = 0;
                            int cw2 = 0;
                            while (p2 < val.size()) {
                                size_t np = nextUtf8Pos(val, p2);
                                int c = utf8Cols(val.substr(p2, np - p2));
                                if (cw2 + c > target)
                                    break;
                                cw2 += c;
                                p2 = np;
                            }
                            pos = p2;
                        } else if (ly == btnY && lx >= okX && lx < okX + bw1) {
                            ok = true;
                        } else if (ly == btnY && lx >= noX && lx < noX + bw2) {
                            cancel = true;
                        }
                    }
                }
            } else if (wc == KEY_BACKSPACE) {
                if (selAll) {
                    val.clear();
                    pos = 0;
                    selAll = false;
                } else if (pos > 0) {
                    size_t p2 = prevUtf8Pos(val, pos);
                    val.erase(p2, pos - p2);
                    pos = p2;
                }
            } else if (wc == KEY_DC) {
                if (selAll) {
                    val.clear();
                    pos = 0;
                    selAll = false;
                } else if (pos < val.size()) {
                    size_t p2 = nextUtf8Pos(val, pos);
                    val.erase(pos, p2 - pos);
                }
            } else if (wc == KEY_LEFT) {
                if (selAll) {
                    pos = 0;
                    selAll = false;
                } else {
                    pos = prevUtf8Pos(val, pos);
                }
            } else if (wc == KEY_RIGHT) {
                if (selAll) {
                    pos = val.size();
                    selAll = false;
                } else {
                    pos = nextUtf8Pos(val, pos);
                }
            } else if (wc == KEY_HOME) {
                pos = 0;
                selAll = false;
            } else if (wc == KEY_END) {
                pos = val.size();
                selAll = false;
            } else if (wc == KEY_ENTER) {
                ok = true;
            } else if (wc == KEY_RESIZE) {
                cancel = true;
            }
        } else {
            if (wc == 27) {
                cancel = true;
            } else if (wc == '\n' || wc == '\r') {
                ok = true;
            } else if (wc == 8 || wc == 127) {
                if (selAll) {
                    val.clear();
                    pos = 0;
                    selAll = false;
                } else if (pos > 0) {
                    size_t p2 = prevUtf8Pos(val, pos);
                    val.erase(p2, pos - p2);
                    pos = p2;
                }
            } else if (wc >= 32) {
                std::string u = toUtf8((wchar_t)wc);
                if (!u.empty()) {
                    if (selAll) {
                        val.clear();
                        pos = 0;
                        selAll = false;
                    }
                    val.insert(pos, u);
                    pos += u.size();
                }
            }
        }
    }

    fx.close();
    delwin(win);
    if (ok)
        value = val;
    return ok;
}

App::Cmd App::popupMenu(const std::vector<MenuItem>& items, int px, int py) {
    if (COLS < 20 || LINES < 8 || items.empty())
        return CMD_NONE;

    int maxCols = 10;
    for (const auto& it : items) {
        if (!it.sep)
            maxCols = std::max(maxCols, utf8Cols(it.label));
    }
    int w = std::min(COLS - 2, maxCols + 6);
    int total = (int)items.size();
    int h = std::min(total + 2, LINES - 2);
    int n = h - 2;
    int x = std::clamp(px, 0, std::max(0, COLS - w));
    int y = std::clamp(py, 0, std::max(0, LINES - h));

    WINDOW* win = newwin(h, w, y, x);
    if (!win)
        return CMD_NONE;
    keypad(win, TRUE);
    WindowAnimator fx(win, y, x, w, h, animations, true);

    auto firstEnabled = [&]() {
        for (int i = 0; i < total; ++i)
            if (!items[i].sep && items[i].enabled)
                return i;
        return -1;
    };
    auto lastEnabled = [&]() {
        for (int i = total - 1; i >= 0; --i)
            if (!items[i].sep && items[i].enabled)
                return i;
        return -1;
    };

    int focus = firstEnabled();
    int top = 0;
    auto clampView = [&]() {
        if (focus < 0)
            return;
        if (focus < top)
            top = focus;
        if (focus >= top + n)
            top = focus - n + 1;
        top = std::clamp(top, 0, std::max(0, total - n));
    };
    clampView();

    Cmd ret = CMD_NONE;
    bool close = false;
    int mouseY = -1, mouseX = -1;
    bool mouseValid = false;

    while (ret == CMD_NONE && !close) {
        werase(win);
        box(win, 0, 0);
        int hoverAi = -1;
        if (mouseValid && mouseY >= 1 && mouseY <= n && mouseX >= 1 && mouseX < w - 1) {
            int idx = top + (mouseY - 1);
            if (idx >= 0 && idx < total && !items[idx].sep && items[idx].enabled)
                hoverAi = idx;
        }
        for (int i = 0; i < n; ++i) {
            int ai = top + i;
            if (ai >= total)
                break;
            if (items[ai].sep) {
                mvwhline(win, 1 + i, 1, ACS_HLINE, w - 2);
                continue;
            }
            chtype attr = 0;
            if (!items[ai].enabled)
                attr |= A_DIM;
            if (ai == focus)
                attr = (hoverAi == ai ? attrSelHover : attrSel) | A_BOLD;
            else if (hoverAi == ai)
                attr = attrHover | A_BOLD;
            std::string text = "  " + items[ai].label;
            if (hoverAi == ai)
                wput(win, 1 + i, 1, w - 2, "", attr);
            wput(win, 1 + i, 1, w - 2, text, attr);
        }
        if (top > 0)
            mvwaddch(win, 1, w - 2, ACS_UARROW);
        if (top + n < total)
            mvwaddch(win, h - 2, w - 2, ACS_DARROW);
        fx.present();

        wint_t wc = 0;
        int r = wget_wch(win, &wc);
        if (r == ERR)
            break;
        if (r == KEY_CODE_YES) {
            if (wc == KEY_MOUSE) {
                MEVENT ev;
                if (getmouse(&ev) == OK) {
                    if (ev.bstate & REPORT_MOUSE_POSITION) {
                        mouseValid = true;
                        mouseY = ev.y - y;
                        mouseX = ev.x - x;
                    } else if (ev.bstate & (BUTTON1_PRESSED | BUTTON1_CLICKED | BUTTON1_DOUBLE_CLICKED)) {
                        int ly = ev.y - y;
                        int lx = ev.x - x;
                        if (ly >= 1 && ly <= n && lx >= 1 && lx < w - 1) {
                            int idx = top + (ly - 1);
                            if (idx >= 0 && idx < total && !items[idx].sep && items[idx].enabled)
                                ret = items[idx].cmd;
                            else if (idx >= total)
                                close = true;
                        } else {
                            close = true;
                        }
                    }
                }
            } else if (wc == KEY_UP || wc == KEY_DOWN) {
                int dir = (wc == KEY_UP) ? -1 : 1;
                if (focus < 0) {
                    focus = firstEnabled();
                } else {
                    int i = focus;
                    for (int steps = 0; steps < total; ++steps) {
                        i = (i + dir + total) % total;
                        if (!items[i].sep && items[i].enabled) {
                            focus = i;
                            break;
                        }
                    }
                }
                clampView();
            } else if (wc == KEY_HOME) {
                focus = firstEnabled();
                top = 0;
            } else if (wc == KEY_END) {
                focus = lastEnabled();
                top = std::max(0, total - n);
            } else if (wc == KEY_ENTER) {
                if (focus >= 0 && focus < total && items[focus].enabled && !items[focus].sep)
                    ret = items[focus].cmd;
            } else if (wc == KEY_RESIZE) {
                close = true;
            }
        } else {
            if (wc == 27) {
                close = true;
            } else if (wc == '\n' || wc == '\r') {
                if (focus >= 0 && focus < total && items[focus].enabled && !items[focus].sep)
                    ret = items[focus].cmd;
            }
        }
    }

    fx.close();
    delwin(win);
    return ret;
}

int main(int argc, char** argv) {
    plat::initConsole();
    std::vector<std::string> args = plat::commandLineArgs(argc, argv);
    if (args.size() >= 4 && args[1] == "--task-runner")
        return runTaskJob(plat::pathFromUtf8(args[2]), plat::pathFromUtf8(args[3]));
    fs::path configPath = configFilePath();
    AppSettings settings;
    readConfig(configPath, settings);
    i18n::Lang lang;
    if (!i18n::detectLanguageOverride(lang)) {
        if (settings.hasLanguage)
            lang = settings.lang;
        else
            lang = i18n::detectLanguage();
    }
    i18n::setLanguage(lang);

    fs::path start;
    bool haveStart = false;
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg == "-h" || arg == "--help") {
            std::printf(i18n::text(i18n::Key::Usage), args[0].c_str());
            std::printf("%s", i18n::text(i18n::Key::AppDescription));
            std::printf("%s", i18n::text(i18n::Key::HelpOption));
            std::printf("%s", i18n::text(i18n::Key::LangOption));
            return 0;
        }
        if (arg == "--lang") {
            if (i + 1 >= args.size()) {
                std::fprintf(stderr, "%s", i18n::text(i18n::Key::LangRequired));
                return 1;
            }
            const std::string& value = args[++i];
            i18n::Lang lang;
            if (!i18n::parseLanguage(value, lang)) {
                std::fprintf(stderr, i18n::text(i18n::Key::UnknownLanguage),
                             value.c_str());
                return 1;
            }
            i18n::setLanguage(lang);
            continue;
        }
        if (arg.rfind("--lang=", 0) == 0) {
            const std::string value = arg.substr(7);
            i18n::Lang lang;
            if (!i18n::parseLanguage(value, lang)) {
                std::fprintf(stderr, i18n::text(i18n::Key::UnknownLanguage),
                             value.c_str());
                return 1;
            }
            i18n::setLanguage(lang);
            continue;
        }
        if (!haveStart) {
            start = plat::pathFromUtf8(arg);
            haveStart = true;
        }
    }
    if (!haveStart)
        start = fs::current_path();

    std::error_code configEc;
    if (!fs::exists(configPath, configEc) && !configEc)
        writeConfig(configPath, i18n::language(), settings.theme,
                    settings.highContrast, settings.animations);

    try {
        App app(start, settings.theme, settings.highContrast, settings.animations);
        app.run();
    } catch (const std::exception& e) {
        endwin();
        std::fprintf(stderr, i18n::text(i18n::Key::ErrorPrefix), e.what());
        return 1;
    }
    return 0;
}
