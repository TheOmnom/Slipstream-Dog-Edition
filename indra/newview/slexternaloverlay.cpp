/**
 * @file slexternaloverlay.cpp
 * @brief External API Overlay floater and loopback HTTP/JSON/image server.
 */

#include "llviewerprecompiledheaders.h"

#include "slexternaloverlay.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <boost/json.hpp>

#include "fsyspath.h"
#include "llapp.h"
#include "llbase64.h"
#include "llbutton.h"
#include "llchatimagegif.h"
#include "llchatimagewebp.h"
#include "llcheckboxctrl.h"
#include "lldraghandle.h"
#include "llfloaterreg.h"
#include "llfontgl.h"
#include "llgl.h"
#include "llimage.h"
#include "llimagebmp.h"
#include "llimagejpeg.h"
#include "llimagepng.h"
#include "llimagetga.h"
#include "llrender2dutils.h"
#include "llresizebar.h"
#include "llresizehandle.h"
#include "llsliderctrl.h"
#include "lltextbox.h"
#include "lltexteditor.h"
#include "llui.h"
#include "llviewercontrol.h"
#include "llwindow.h"

#if LL_WINDOWS
#include "llwin32headers.h"
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace
{
#if LL_WINDOWS
    using SocketType = SOCKET;
    constexpr SocketType kInvalidSock = INVALID_SOCKET;
    void closeSock(SocketType s)
    {
        if (s != INVALID_SOCKET)
        {
            closesocket(s);
        }
    }
    bool setNonBlocking(SocketType s)
    {
        u_long mode = 1;
        return ioctlsocket(s, FIONBIO, &mode) == 0;
    }
    bool setBlocking(SocketType s)
    {
        u_long mode = 0;
        return ioctlsocket(s, FIONBIO, &mode) == 0;
    }
    void setRecvTimeoutMs(SocketType s, int ms)
    {
        DWORD tv = static_cast<DWORD>(ms);
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
    }
    void shutdownWrite(SocketType s)
    {
        if (s != INVALID_SOCKET)
        {
            shutdown(s, SD_SEND);
        }
    }
    int lastSockErr()
    {
        return WSAGetLastError();
    }
#else
    using SocketType = int;
    constexpr SocketType kInvalidSock = -1;
    void closeSock(SocketType s)
    {
        if (s >= 0)
        {
            close(s);
        }
    }
    bool setNonBlocking(SocketType s)
    {
        int flags = fcntl(s, F_GETFL, 0);
        return flags >= 0 && fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0 && fcntl(s, F_SETFD, FD_CLOEXEC) == 0;
    }
    bool setBlocking(SocketType s)
    {
        int flags = fcntl(s, F_GETFL, 0);
        return flags >= 0 && fcntl(s, F_SETFL, flags & ~O_NONBLOCK) == 0;
    }
    void setRecvTimeoutMs(SocketType s, int ms)
    {
        struct timeval tv;
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    }
    void shutdownWrite(SocketType s)
    {
        if (s >= 0)
        {
            shutdown(s, SHUT_WR);
        }
    }
    int lastSockErr()
    {
        return errno;
    }
#endif

    constexpr size_t MAX_HEADER_BYTES = 16 * 1024;
    constexpr size_t MAX_BODY_BYTES   = 8 * 1024 * 1024;
    constexpr S32    MAX_IMAGE_DIM    = 4096;
    constexpr U32    DEFAULT_PORT     = 47621;

    struct OverlayEntry
    {
        U64                    id = 0;
        std::string            prefix;
        std::string            text;
        std::string            color;
        std::string            prefixColor;
        S64                    timestampMs = 0;
        U64                    imageId = 0;
        LLPointer<LLImageRaw>  imageRaw;
        S32                    imageOrigW = 0;
        S32                    imageOrigH = 0;
        S32                    imageReqW  = 0;
        S32                    imageReqH  = 0;
    };

    struct OverlayStore
    {
        std::mutex               mutex;
        std::deque<OverlayEntry> entries;
        U64                      nextId        = 1;
        U64                      nextImageId   = 1;
        U64                      revision      = 1;
        U64                      imageRevision = 1;
        U32                      maxLines      = 200;
        std::string              title         = "External Overlay";
        std::string              fontSize      = "medium"; // "small" | "medium" | "large" | "xlarge" | "huge" | "<size>"
        std::string              fontFamily;
        std::string              fontPath;

        // Dedicated pinned image slot
        LLPointer<LLImageRaw>    pinnedRaw;
        S32                      pinnedOrigW    = 0;
        S32                      pinnedOrigH    = 0;
        F32                      pinnedAlpha    = 1.0f;
        std::string              pinnedFit      = "contain";  // "contain" | "cover" | "stretch"
        std::string              pinnedPosition = "top";      // "top" | "background" | "only"

        // Pending main-thread UI actions queued by HTTP calls
        bool                     hasPendingVisible      = false;
        bool                     pendingVisible         = false;
        bool                     hasPendingOpacity      = false;
        F32                      pendingOpacity         = 0.75f;
        bool                     hasPendingClickThrough = false;
        bool                     pendingClickThrough    = false;

        // Snapshot updated by main thread for GET /status
        bool                     statusVisible          = false;
        F32                      statusOpacity          = 0.75f;
        bool                     statusClickThrough     = false;
    };

    OverlayStore       gStore;
    std::atomic<bool>  gStopFlag{false};
    std::atomic<bool>  gServerRunning{false};
    std::atomic<U32>   gActivePort{0};
    std::mutex         gServerMutex;
    std::thread        gServerThread;
    std::string        gLastError;
    U32                gConfiguredPort    = 0;
    bool               gConfiguredEnabled = false;
    U64                gLastIdleRevision  = 0;

    // UI image wrapper returning custom display dimensions while keeping LLUIImage's texture draw path.
    class OverlayUIImage final : public LLUIImage
    {
    public:
        OverlayUIImage(const std::string& name, LLPointer<LLTexture> image, S32 disp_w, S32 disp_h)
            : LLUIImage(name, std::move(image))
            , mDispW(disp_w)
            , mDispH(disp_h)
        {
        }

        S32 getWidth() const override { return mDispW; }
        S32 getHeight() const override { return mDispH; }

    private:
        S32 mDispW = 1;
        S32 mDispH = 1;
    };

    S64 nowEpochMs()
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
    }

    std::string toLowerAscii(std::string s)
    {
        for (char& c : s)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return s;
    }

    std::string trimAscii(std::string s)
    {
        auto is_ws = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
        while (!s.empty() && is_ws(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
        while (!s.empty() && is_ws(static_cast<unsigned char>(s.back()))) s.pop_back();
        return s;
    }

    std::string pathToUtf8(const std::filesystem::path& p)
    {
        const auto u8 = p.generic_u8string();
        return std::string(u8.begin(), u8.end());
    }

    bool hasSupportedFontExt(const std::filesystem::path& p)
    {
        const auto u8 = p.extension().u8string();
        const std::string ext = toLowerAscii(std::string(u8.begin(), u8.end()));
        return ext == ".ttf" || ext == ".otf" || ext == ".ttc";
    }

    std::string cleanWinFontName(std::string name)
    {
        for (const char* suffix : { " (TrueType)", " (OpenType)", " (All res)", " (VGA res)" })
        {
            const std::string lsuf = toLowerAscii(suffix);
            const std::string lname = toLowerAscii(name);
            if (lname.size() >= lsuf.size() && lname.compare(lname.size() - lsuf.size(), lsuf.size(), lsuf) == 0)
            {
                name.erase(name.size() - lsuf.size());
                break;
            }
        }
        return trimAscii(name);
    }

#if LL_WINDOWS
    std::string wideToUtf8(const wchar_t* w)
    {
        if (!w || !*w) return {};
        const int need = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
        if (need <= 1) return {};
        std::string out(static_cast<size_t>(need - 1), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w, -1, out.data(), need, nullptr, nullptr);
        return out;
    }
#endif

    struct SystemFontEntry
    {
        std::string name;
        std::string file;
        std::string path;
    };

    std::mutex                   gFontCatalogMutex;
    bool                         gFontCatalogLoaded = false;
    std::vector<SystemFontEntry> gFontCatalog;

    const std::vector<SystemFontEntry>& getSystemFonts(bool force_refresh = false)
    {
        std::lock_guard<std::mutex> lock(gFontCatalogMutex);
        if (gFontCatalogLoaded && !force_refresh)
        {
            return gFontCatalog;
        }

        std::vector<SystemFontEntry> found;
        std::map<std::string, size_t> seen_paths;

        auto add_entry = [&](const std::string& raw_name, const std::filesystem::path& p)
        {
            std::error_code ec;
            if (!hasSupportedFontExt(p) || !std::filesystem::is_regular_file(p, ec))
            {
                return;
            }
            const std::string norm_path = pathToUtf8(p);
            const std::string key = toLowerAscii(norm_path);
            if (seen_paths.find(key) != seen_paths.end())
            {
                return;
            }
            SystemFontEntry e;
            const auto file_u8 = p.filename().u8string();
            const auto stem_u8 = p.stem().u8string();
            e.file = std::string(file_u8.begin(), file_u8.end());
            e.path = norm_path;
            e.name = trimAscii(raw_name);
            if (e.name.empty())
            {
                e.name = std::string(stem_u8.begin(), stem_u8.end());
            }
            seen_paths[key] = found.size();
            found.push_back(std::move(e));
        };

#if LL_WINDOWS
        const std::filesystem::path sys_fonts_dir = fsyspath(LLFontGL::getFontPathSystem());
        for (HKEY hive : { HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER })
        {
            HKEY hKey = nullptr;
            if (RegOpenKeyExW(hive, L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts", 0, KEY_READ, &hKey) == ERROR_SUCCESS)
            {
                wchar_t val_name[512];
                BYTE    val_data[2048];
                DWORD   idx = 0;
                while (true)
                {
                    DWORD name_len = 512;
                    DWORD data_len = sizeof(val_data);
                    DWORD type = 0;
                    const LONG rc = RegEnumValueW(hKey, idx++, val_name, &name_len, nullptr, &type, val_data, &data_len);
                    if (rc == ERROR_NO_MORE_ITEMS)
                    {
                        break;
                    }
                    if (rc != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ) || data_len < sizeof(wchar_t))
                    {
                        continue;
                    }
                    const wchar_t* wfile = reinterpret_cast<const wchar_t*>(val_data);
                    std::filesystem::path fp = fsyspath(wideToUtf8(wfile));
                    if (fp.is_relative())
                    {
                        fp = sys_fonts_dir / fp;
                    }
                    add_entry(cleanWinFontName(wideToUtf8(val_name)), fp);
                }
                RegCloseKey(hKey);
            }
        }

        std::vector<std::filesystem::path> scan_dirs = { sys_fonts_dir };
        if (const wchar_t* local_app = _wgetenv(L"LOCALAPPDATA"); local_app && *local_app)
        {
            scan_dirs.push_back(fsyspath(wideToUtf8(local_app)) / "Microsoft" / "Windows" / "Fonts");
        }
        for (const auto& dir : scan_dirs)
        {
            std::error_code ec;
            if (!std::filesystem::is_directory(dir, ec)) continue;
            for (const auto& entry : std::filesystem::directory_iterator(dir, ec))
            {
                if (ec) break;
                if (entry.is_regular_file(ec))
                {
                    add_entry({}, entry.path());
                }
            }
        }
#else
        std::vector<std::filesystem::path> scan_dirs = {
            fsyspath(LLFontGL::getFontPathSystem()),
            fsyspath("/usr/share/fonts"),
            fsyspath("/usr/local/share/fonts"),
            fsyspath("/Library/Fonts"),
            fsyspath("/System/Library/Fonts"),
        };
        if (const char* home = std::getenv("HOME"); home && *home)
        {
            scan_dirs.push_back(fsyspath(home) / ".local" / "share" / "fonts");
            scan_dirs.push_back(fsyspath(home) / "Library" / "Fonts");
        }
        for (const auto& dir : scan_dirs)
        {
            std::error_code ec;
            if (!std::filesystem::is_directory(dir, ec)) continue;
            for (const auto& entry : std::filesystem::recursive_directory_iterator(
                     dir, std::filesystem::directory_options::skip_permission_denied, ec))
            {
                if (ec) break;
                if (entry.is_regular_file(ec))
                {
                    add_entry({}, entry.path());
                }
            }
        }
#endif

        std::sort(found.begin(), found.end(), [](const SystemFontEntry& a, const SystemFontEntry& b)
        {
            const std::string la = toLowerAscii(a.name);
            const std::string lb = toLowerAscii(b.name);
            if (la != lb) return la < lb;
            return toLowerAscii(a.file) < toLowerAscii(b.file);
        });

        gFontCatalog = std::move(found);
        gFontCatalogLoaded = true;
        return gFontCatalog;
    }

    bool resolveSystemFontRequest(const std::string& family_in,
                                  const std::string& path_in,
                                  std::string& out_family,
                                  std::string& out_path,
                                  std::string& out_error)
    {
        const std::string fam = trimAscii(family_in);
        const std::string fpath = trimAscii(path_in);
        const std::string lfam = toLowerAscii(fam);

        if (fpath.empty() && (fam.empty() || lfam == "default" || lfam == "sansserif" || lfam == "viewer" || lfam == "none"))
        {
            out_family.clear();
            out_path.clear();
            return true;
        }

        const std::string direct_candidate = !fpath.empty() ? fpath : fam;
        std::filesystem::path direct_p = fsyspath(direct_candidate);
        std::error_code ec;
        if (direct_p.is_absolute() && std::filesystem::is_regular_file(direct_p, ec))
        {
            if (!hasSupportedFontExt(direct_p))
            {
                out_error = "Unsupported font extension (expected .ttf, .otf, or .ttc)";
                return false;
            }
            out_path = pathToUtf8(direct_p);
            const auto stem_u8 = direct_p.stem().u8string();
            out_family = !fam.empty() && fpath.empty() ? std::string(stem_u8.begin(), stem_u8.end())
                       : (!fam.empty() ? fam : std::string(stem_u8.begin(), stem_u8.end()));
            return true;
        }
        if (!fpath.empty())
        {
            out_error = "Font file not found or unsupported extension: " + fpath;
            return false;
        }

        const auto& catalog = getSystemFonts(false);
        const std::string q = lfam;
        const SystemFontEntry* match = nullptr;

        for (const auto& e : catalog)
        {
            const std::string ln = toLowerAscii(e.name);
            const std::string lf = toLowerAscii(e.file);
            const auto stem_u8 = fsyspath(e.file).stem().u8string();
            const std::string ls = toLowerAscii(std::string(stem_u8.begin(), stem_u8.end()));
            if (ln == q || lf == q || ls == q)
            {
                match = &e;
                break;
            }
        }
        if (!match)
        {
            for (const auto& e : catalog)
            {
                std::string ln = toLowerAscii(e.name);
                constexpr const char* reg = " regular";
                if (ln.size() > 8 && ln.compare(ln.size() - 8, 8, reg) == 0)
                {
                    ln.erase(ln.size() - 8);
                }
                if (ln == q)
                {
                    match = &e;
                    break;
                }
            }
        }
        if (!match)
        {
            const bool q_styled = (q.find("bold") != std::string::npos
                                || q.find("italic") != std::string::npos
                                || q.find("light") != std::string::npos
                                || q.find("semibold") != std::string::npos);
            for (const auto& e : catalog)
            {
                const std::string ln = toLowerAscii(e.name);
                if (ln.size() > q.size() && ln.compare(0, q.size(), q) == 0 && (ln[q.size()] == ' ' || ln[q.size()] == '&'))
                {
                    const bool is_styled = (ln.find("bold") != std::string::npos
                                         || ln.find("italic") != std::string::npos
                                         || ln.find("light") != std::string::npos
                                         || ln.find("semibold") != std::string::npos);
                    if (!match || (!q_styled && !is_styled))
                    {
                        match = &e;
                        if (q_styled || !is_styled)
                        {
                            break;
                        }
                    }
                }
            }
        }

        if (!match)
        {
            out_error = "System font not found: " + fam;
            return false;
        }
        out_family = match->name;
        out_path   = match->path;
        return true;
    }

    std::string formatSizeNumber(double val)
    {
        const double clamped = llclamp(val, 6.0, 72.0);
        const double rounded = std::round(clamped * 2.0) / 2.0;
        if (std::abs(rounded - std::round(rounded)) < 0.05)
        {
            return std::to_string(static_cast<int>(std::llround(rounded)));
        }
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.1f", rounded);
        return std::string(buf);
    }

    bool parseFontSizeSpec(const boost::json::value& v, std::string& out_normalized)
    {
        if (v.is_double())
        {
            out_normalized = formatSizeNumber(v.as_double());
            return true;
        }
        if (v.is_int64())
        {
            out_normalized = formatSizeNumber(static_cast<double>(v.as_int64()));
            return true;
        }
        if (v.is_uint64())
        {
            out_normalized = formatSizeNumber(static_cast<double>(v.as_uint64()));
            return true;
        }
        if (v.is_string())
        {
            std::string s = toLowerAscii(trimAscii(std::string(v.as_string())));
            if (const size_t paren = s.find('('); paren != std::string::npos)
            {
                s = trimAscii(s.substr(0, paren));
            }
            if (s == "small" || s == "medium" || s == "large")
            {
                out_normalized = s;
                return true;
            }
            if (s == "xlarge" || s == "x-large" || s == "xl")
            {
                out_normalized = "xlarge";
                return true;
            }
            if (s == "huge" || s == "xxlarge" || s == "xx-large" || s == "xxl")
            {
                out_normalized = "huge";
                return true;
            }
            bool is_pt = false;
            if (s.size() > 2 && s.compare(s.size() - 2, 2, "pt") == 0)
            {
                is_pt = true;
                s = trimAscii(s.substr(0, s.size() - 2));
            }
            else if (s.size() > 2 && s.compare(s.size() - 2, 2, "px") == 0)
            {
                s = trimAscii(s.substr(0, s.size() - 2));
            }
            if (!s.empty())
            {
                char* endp = nullptr;
                const double val = std::strtod(s.c_str(), &endp);
                if (endp != s.c_str() && *endp == '\0' && val > 0.0)
                {
                    out_normalized = formatSizeNumber(val) + (is_pt ? "pt" : "");
                    return true;
                }
            }
        }
        return false;
    }

    F32 fontSizeToPoints(const std::string& fs)
    {
        // Preset pixel sizes (at 96 DPI: pt = px * 0.75):
        // Small (11) -> 8.25pt, Medium (14) -> 10.5pt, Large (18) -> 13.5pt, X-Large (24) -> 18.0pt, Huge (30) -> 22.5pt
        if (fs == "small")  return 8.25f;
        if (fs == "medium") return 10.5f;
        if (fs == "large")  return 13.5f;
        if (fs == "xlarge") return 18.0f;
        if (fs == "huge")   return 22.5f;
        if (!fs.empty())
        {
            const bool is_pt = fs.size() > 2 && fs.compare(fs.size() - 2, 2, "pt") == 0;
            const std::string num = is_pt ? fs.substr(0, fs.size() - 2) : fs;
            char* endp = nullptr;
            const float val = std::strtof(num.c_str(), &endp);
            if (endp != num.c_str() && val > 0.0f)
            {
                const float clamped = llclamp(val, 6.0f, 72.0f);
                return is_pt ? clamped : (clamped * 0.75f);
            }
        }
        return 10.5f;
    }

    std::string urlDecode(const std::string& s)
    {
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size(); ++i)
        {
            if (s[i] == '+')
            {
                out.push_back(' ');
            }
            else if (s[i] == '%' && i + 2 < s.size()
                     && std::isxdigit(static_cast<unsigned char>(s[i + 1]))
                     && std::isxdigit(static_cast<unsigned char>(s[i + 2])))
            {
                const unsigned int ch = static_cast<unsigned int>(std::strtoul(s.substr(i + 1, 2).c_str(), nullptr, 16));
                out.push_back(static_cast<char>(ch));
                i += 2;
            }
            else
            {
                out.push_back(s[i]);
            }
        }
        return out;
    }

    std::map<std::string, std::string> parseQueryParams(const std::string& target)
    {
        std::map<std::string, std::string> params;
        const size_t q = target.find('?');
        if (q == std::string::npos || q + 1 >= target.size())
        {
            return params;
        }
        std::istringstream iss(target.substr(q + 1));
        std::string pair;
        while (std::getline(iss, pair, '&'))
        {
            if (pair.empty()) continue;
            const size_t eq = pair.find('=');
            if (eq == std::string::npos)
            {
                params[toLowerAscii(urlDecode(pair))] = "1";
            }
            else
            {
                params[toLowerAscii(urlDecode(pair.substr(0, eq)))] = urlDecode(pair.substr(eq + 1));
            }
        }
        return params;
    }

    std::string jsonStr(const boost::json::object& obj, const char* key, const std::string& def = {})
    {
        if (const boost::json::value* v = obj.if_contains(key); v && v->is_string())
        {
            return std::string(v->as_string());
        }
        return def;
    }

    bool jsonNumber(const boost::json::object& obj, const char* key, double& out)
    {
        const boost::json::value* v = obj.if_contains(key);
        if (!v) return false;
        if (v->is_double()) { out = v->as_double(); return true; }
        if (v->is_int64())  { out = static_cast<double>(v->as_int64()); return true; }
        if (v->is_uint64()) { out = static_cast<double>(v->as_uint64()); return true; }
        return false;
    }

    bool parseHexColor(const std::string& hex, LLColor4& out)
    {
        if (hex.empty()) return false;
        std::string s = hex;
        if (s.front() == '#') s.erase(s.begin());
        if (s.size() != 6 && s.size() != 8) return false;
        for (char c : s)
        {
            if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
        }
        const unsigned long r = std::strtoul(s.substr(0, 2).c_str(), nullptr, 16);
        const unsigned long g = std::strtoul(s.substr(2, 2).c_str(), nullptr, 16);
        const unsigned long b = std::strtoul(s.substr(4, 2).c_str(), nullptr, 16);
        const unsigned long a = (s.size() == 8) ? std::strtoul(s.substr(6, 2).c_str(), nullptr, 16) : 255ul;
        out.setVec(r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);
        return true;
    }

    struct DecodedImage
    {
        LLPointer<LLImageRaw> raw;
        S32 origW = 0;
        S32 origH = 0;
    };

    bool decodeImageBytes(const std::string& bytes,
                          const std::string& hint,
                          S32 box_w,
                          S32 box_h,
                          S32 pot_max,
                          DecodedImage& out,
                          std::string& out_error)
    {
        out = DecodedImage{};
        if (bytes.empty())
        {
            out_error = "Empty image payload";
            return false;
        }
        if (bytes.size() > MAX_BODY_BYTES)
        {
            out_error = "Image exceeds 8 MiB limit";
            return false;
        }

        const U8* data = reinterpret_cast<const U8*>(bytes.data());
        const size_t len = bytes.size();
        const std::string lower_hint = toLowerAscii(hint);

        const bool is_png  = len >= 8 && std::memcmp(data, "\x89PNG\r\n\x1a\n", 8) == 0;
        const bool is_jpeg = len >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF;
        const bool is_webp = len >= 12 && std::memcmp(data, "RIFF", 4) == 0 && std::memcmp(data + 8, "WEBP", 4) == 0;
        const bool is_gif  = len >= 6 && (std::memcmp(data, "GIF87a", 6) == 0 || std::memcmp(data, "GIF89a", 6) == 0);
        const bool is_bmp  = len >= 2 && data[0] == 'B' && data[1] == 'M';
        const bool is_tga  = !is_png && !is_jpeg && !is_webp && !is_gif && !is_bmp
                          && (lower_hint.find("tga") != std::string::npos || lower_hint.find("targa") != std::string::npos);

        if (is_gif || is_webp)
        {
            LLChatImageGif::Params params;
            params.still_box_w = box_w;
            params.still_box_h = box_h;
            params.anim_box_w  = box_w;
            params.anim_box_h  = box_h;
            params.pot_max     = pot_max;
            params.max_dim     = MAX_IMAGE_DIM;
            params.max_frames  = 1;

            LLChatImageGif::Result res;
            if (is_webp)
            {
                LLChatImageWebP::decode(data, len, params, res);
            }
            else
            {
                LLChatImageGif::decode(data, len, params, res);
            }
            if (!res.ok || res.frames.empty() || res.frames[0].isNull())
            {
                out_error = res.reason.empty() ? "Failed to decode animated/WebP/GIF image" : res.reason;
                return false;
            }
            out.raw   = res.frames[0];
            out.origW = res.orig_w;
            out.origH = res.orig_h;
            return true;
        }

        LLPointer<LLImageFormatted> formatted;
        if (is_png)       formatted = new LLImagePNG();
        else if (is_jpeg) formatted = new LLImageJPEG();
        else if (is_bmp)  formatted = new LLImageBMP();
        else if (is_tga)  formatted = new LLImageTGA();
        else
        {
            out_error = "Unsupported or unrecognized image format (supported: PNG, JPEG, WebP, GIF, BMP, TGA)";
            return false;
        }

        U8* dst = formatted->allocateData(static_cast<S32>(len));
        if (!dst)
        {
            out_error = "Out of memory allocating formatted image buffer";
            return false;
        }
        std::memcpy(dst, data, len);
        if (!formatted->updateData() || formatted->getWidth() <= 0 || formatted->getHeight() <= 0)
        {
            out_error = "Invalid image header";
            return false;
        }
        if (formatted->getWidth() > MAX_IMAGE_DIM || formatted->getHeight() > MAX_IMAGE_DIM)
        {
            out_error = llformat("Image dimensions %d x %d exceed %d limit",
                                 formatted->getWidth(), formatted->getHeight(), MAX_IMAGE_DIM);
            return false;
        }

        LLPointer<LLImageRaw> raw = new LLImageRaw();
        if (!formatted->decode(raw, 0.0f) || raw->isBufferInvalid() || raw->getWidth() <= 0 || raw->getHeight() <= 0)
        {
            out_error = "Could not decode image pixels";
            return false;
        }
        formatted = nullptr;

        // Grey + alpha -> RGBA (LLImageRaw::scale handles 1, 3, and 4 components).
        S32 comps = raw->getComponents();
        if (comps == 2)
        {
            const S32 w = raw->getWidth();
            const S32 h = raw->getHeight();
            LLPointer<LLImageRaw> rgba = new LLImageRaw(static_cast<U16>(w), static_cast<U16>(h), 4);
            if (rgba->isBufferInvalid())
            {
                out_error = "Out of memory converting grey+alpha image";
                return false;
            }
            const U8* src_px = raw->getData();
            U8* dst_px = rgba->getData();
            const size_t count = static_cast<size_t>(w) * static_cast<size_t>(h);
            for (size_t i = 0; i < count; ++i)
            {
                dst_px[i * 4 + 0] = dst_px[i * 4 + 1] = dst_px[i * 4 + 2] = src_px[i * 2 + 0];
                dst_px[i * 4 + 3] = src_px[i * 2 + 1];
            }
            raw = rgba;
            comps = 4;
        }
        if (comps != 1 && comps != 3 && comps != 4)
        {
            out_error = "Unsupported image component count";
            return false;
        }

        out.origW = raw->getWidth();
        out.origH = raw->getHeight();

        // Fit inside (box_w, box_h) without upscaling, then stretch to power-of-two dims for LLViewerTexture.
        const F32 fit = llmin(1.0f, llmin(static_cast<F32>(box_w) / static_cast<F32>(out.origW),
                                          static_cast<F32>(box_h) / static_cast<F32>(out.origH)));
        const S32 target_w = llmax(1, ll_round(static_cast<F32>(out.origW) * fit));
        const S32 target_h = llmax(1, ll_round(static_cast<F32>(out.origH) * fit));
        S32 w = out.origW;
        S32 h = out.origH;
        while (w / 2 >= target_w && h / 2 >= target_h && w >= 2 && h >= 2)
        {
            w /= 2;
            h /= 2;
            if (!raw->scale(w, h))
            {
                out_error = "Failed to downscale image";
                return false;
            }
        }
        const S32 pot_w = LLImageRaw::biasedDimToPowerOfTwo(target_w, pot_max);
        const S32 pot_h = LLImageRaw::biasedDimToPowerOfTwo(target_h, pot_max);
        if (!raw->scale(pot_w, pot_h))
        {
            out_error = "Failed to scale image texture";
            return false;
        }

        out.raw = raw;
        return true;
    }

    bool decodeBase64Image(const std::string& b64_in,
                           S32 box_w,
                           S32 box_h,
                           S32 pot_max,
                           DecodedImage& out,
                           std::string& out_error)
    {
        std::string hint;
        std::string_view sv(b64_in);
        if (sv.size() >= 5 && toLowerAscii(std::string(sv.substr(0, 5))) == "data:")
        {
            const size_t comma = sv.find(',');
            if (comma != std::string_view::npos)
            {
                hint = std::string(sv.substr(5, comma - 5));
                sv.remove_prefix(comma + 1);
            }
        }

        std::string cleaned;
        cleaned.reserve(sv.size());
        for (char c : sv)
        {
            if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            {
                cleaned.push_back(c);
            }
        }
        if (cleaned.empty())
        {
            out_error = "Empty base64 image data";
            return false;
        }

        const std::string raw_bytes = LLBase64::decodeAsString(cleaned);
        if (raw_bytes.empty())
        {
            out_error = "Invalid base64 image payload";
            return false;
        }
        return decodeImageBytes(raw_bytes, hint, box_w, box_h, pot_max, out, out_error);
    }

    bool loadImageFromPath(const std::string& path_utf8,
                           S32 box_w,
                           S32 box_h,
                           S32 pot_max,
                           DecodedImage& out,
                           std::string& out_error)
    {
        if (path_utf8.empty())
        {
            out_error = "Empty image_path";
            return false;
        }
        std::error_code ec;
        const std::filesystem::path fpath = fsyspath(path_utf8);
        if (!std::filesystem::is_regular_file(fpath, ec))
        {
            out_error = "Image file not found: " + path_utf8;
            return false;
        }
        const auto fsz = std::filesystem::file_size(fpath, ec);
        if (ec || fsz == 0 || fsz > MAX_BODY_BYTES)
        {
            out_error = "Image file missing, empty, or exceeds 8 MiB limit";
            return false;
        }
        std::ifstream in(fpath, std::ios::binary);
        if (!in)
        {
            out_error = "Could not open image file: " + path_utf8;
            return false;
        }
        std::string bytes(static_cast<size_t>(fsz), '\0');
        in.read(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        if (!in)
        {
            out_error = "Failed reading image file: " + path_utf8;
            return false;
        }
        const auto ext_u8 = fpath.extension().u8string();
        return decodeImageBytes(bytes, std::string(ext_u8.begin(), ext_u8.end()), box_w, box_h, pot_max, out, out_error);
    }

    bool sendAll(SocketType s, const char* data, size_t len)
    {
        size_t sent = 0;
        while (sent < len)
        {
#if LL_WINDOWS
            int n = send(s, data + sent, static_cast<int>(len - sent), 0);
#else
            ssize_t n = send(s, data + sent, len - sent, 0);
#endif
            if (n <= 0)
            {
                return false;
            }
            sent += static_cast<size_t>(n);
        }
        return true;
    }

    void sendHttpResponse(SocketType s, int code, const char* reason, const std::string& json_body)
    {
        std::ostringstream oss;
        oss << "HTTP/1.1 " << code << " " << reason << "\r\n"
            << "Access-Control-Allow-Origin: *\r\n"
            << "Access-Control-Allow-Methods: GET, POST, DELETE, OPTIONS\r\n"
            << "Access-Control-Allow-Headers: Content-Type\r\n"
            << "Content-Type: application/json; charset=utf-8\r\n"
            << "Content-Length: " << json_body.size() << "\r\n"
            << "Connection: close\r\n\r\n"
            << json_body;
        const std::string resp = oss.str();
        sendAll(s, resp.data(), resp.size());
        shutdownWrite(s);
    }

    boost::json::object buildStatusObjectLocked()
    {
        boost::json::object obj;
        obj["ok"]             = true;
        obj["api_version"]    = "1.0";
        obj["viewer"]         = "Slipstream - Dog Edition";
        obj["port"]           = static_cast<std::uint64_t>(gActivePort.load());
        obj["visible"]        = gStore.hasPendingVisible ? gStore.pendingVisible : gStore.statusVisible;
        obj["opacity"]        = static_cast<double>(gStore.hasPendingOpacity ? gStore.pendingOpacity : gStore.statusOpacity);
        obj["click_through"]  = gStore.hasPendingClickThrough ? gStore.pendingClickThrough : gStore.statusClickThrough;
        obj["title"]          = gStore.title;
        obj["font_size"]      = gStore.fontSize;
        obj["font_family"]    = gStore.fontFamily;
        obj["font_path"]      = gStore.fontPath;
        obj["line_count"]     = static_cast<std::uint64_t>(gStore.entries.size());
        obj["max_lines"]      = static_cast<std::uint64_t>(gStore.maxLines);
        obj["revision"]       = static_cast<std::uint64_t>(gStore.revision);
        obj["has_image"]      = gStore.pinnedRaw.notNull();
        obj["image_width"]    = gStore.pinnedOrigW;
        obj["image_height"]   = gStore.pinnedOrigH;
        obj["image_fit"]      = gStore.pinnedFit;
        obj["image_position"] = gStore.pinnedPosition;
        obj["image_alpha"]    = static_cast<double>(gStore.pinnedAlpha);
        return obj;
    }

    void trimEntriesLocked()
    {
        const size_t limit = (std::max)(static_cast<size_t>(1), static_cast<size_t>(gStore.maxLines));
        while (gStore.entries.size() > limit)
        {
            gStore.entries.pop_front();
        }
    }

    bool populateEntryImageFromObj(const boost::json::object& o, OverlayEntry& e, std::string& out_error)
    {
        if (double rw = 0.0; jsonNumber(o, "image_width", rw))
        {
            e.imageReqW = llclamp(static_cast<S32>(rw), 16, 1024);
        }
        if (double rh = 0.0; jsonNumber(o, "image_height", rh))
        {
            e.imageReqH = llclamp(static_cast<S32>(rh), 16, 1024);
        }

        const std::string b64 = jsonStr(o, "image_base64");
        const std::string fpath = jsonStr(o, "image_path");
        if (b64.empty() && fpath.empty())
        {
            return true;
        }

        DecodedImage dec;
        const bool ok = !b64.empty()
                      ? decodeBase64Image(b64, 512, 512, 512, dec, out_error)
                      : loadImageFromPath(fpath, 512, 512, 512, dec, out_error);
        if (!ok)
        {
            return false;
        }
        e.imageRaw   = dec.raw;
        e.imageOrigW = dec.origW;
        e.imageOrigH = dec.origH;
        return true;
    }

    bool parseIncomingItems(const std::string& content_type,
                            const std::string& body,
                            std::vector<OverlayEntry>& out_items,
                            bool& out_open_requested,
                            std::string& out_error)
    {
        out_items.clear();
        out_open_requested = false;

        const std::string trimmed = trimAscii(body);
        const std::string ct_lower = toLowerAscii(content_type);
        const bool looks_json = ct_lower.find("json") != std::string::npos
                             || (!trimmed.empty() && (trimmed.front() == '{' || trimmed.front() == '['));

        if (!looks_json)
        {
            OverlayEntry e;
            e.text = body;
            e.timestampMs = nowEpochMs();
            out_items.push_back(std::move(e));
            return true;
        }

        boost::system::error_code ec;
        const boost::json::value doc = boost::json::parse(body, ec);
        if (ec)
        {
            out_error = std::string("Invalid JSON: ") + ec.message();
            return false;
        }

        auto push_obj = [&](const boost::json::object& o) -> bool
        {
            OverlayEntry e;
            e.prefix      = jsonStr(o, "prefix");
            e.text        = jsonStr(o, "text");
            e.color       = jsonStr(o, "color");
            e.prefixColor = jsonStr(o, "prefix_color");
            e.timestampMs = nowEpochMs();
            if (!populateEntryImageFromObj(o, e, out_error))
            {
                return false;
            }
            out_items.push_back(std::move(e));
            return true;
        };

        if (doc.is_string())
        {
            OverlayEntry e;
            e.text = std::string(doc.as_string());
            e.timestampMs = nowEpochMs();
            out_items.push_back(std::move(e));
            return true;
        }

        if (doc.is_array())
        {
            for (const auto& item : doc.as_array())
            {
                if (item.is_string())
                {
                    OverlayEntry e;
                    e.text = std::string(item.as_string());
                    e.timestampMs = nowEpochMs();
                    out_items.push_back(std::move(e));
                }
                else if (item.is_object())
                {
                    if (!push_obj(item.as_object())) return false;
                }
            }
            return true;
        }

        if (!doc.is_object())
        {
            out_error = "JSON body must be an object, array, or string";
            return false;
        }

        const boost::json::object& obj = doc.as_object();
        if (const boost::json::value* ov = obj.if_contains("open"); ov && ov->is_bool())
        {
            out_open_requested = ov->as_bool();
        }

        if (const boost::json::value* lines_val = obj.if_contains("lines"); lines_val && lines_val->is_array())
        {
            for (const auto& item : lines_val->as_array())
            {
                if (item.is_string())
                {
                    OverlayEntry e;
                    e.text = std::string(item.as_string());
                    e.timestampMs = nowEpochMs();
                    out_items.push_back(std::move(e));
                }
                else if (item.is_object())
                {
                    if (!push_obj(item.as_object())) return false;
                }
            }
            return true;
        }

        return push_obj(obj);
    }

    std::string normalizePath(const std::string& target)
    {
        const size_t q = target.find('?');
        std::string path = (q == std::string::npos) ? target : target.substr(0, q);
        if (path.compare(0, 7, "/api/v1") == 0)
        {
            path.erase(0, 7);
            if (path.empty()) path = "/";
        }
        return path;
    }

    bool validFit(const std::string& f)
    {
        return f == "contain" || f == "cover" || f == "stretch";
    }

    bool validPosition(const std::string& p)
    {
        return p == "top" || p == "background" || p == "only";
    }

    void handleClient(SocketType client)
    {
        setBlocking(client);
        setRecvTimeoutMs(client, 5000);

        std::string raw;
        raw.reserve(2048);
        size_t header_end = std::string::npos;
        size_t delim_len = 0;

        char buf[4096];
        while (raw.size() < MAX_HEADER_BYTES)
        {
#if LL_WINDOWS
            int n = recv(client, buf, sizeof(buf), 0);
#else
            ssize_t n = recv(client, buf, sizeof(buf), 0);
#endif
            if (n <= 0)
            {
                closeSock(client);
                return;
            }
            raw.append(buf, static_cast<size_t>(n));
            if (size_t pos = raw.find("\r\n\r\n"); pos != std::string::npos)
            {
                header_end = pos;
                delim_len = 4;
                break;
            }
            if (size_t pos = raw.find("\n\n"); pos != std::string::npos)
            {
                header_end = pos;
                delim_len = 2;
                break;
            }
        }

        if (header_end == std::string::npos)
        {
            sendHttpResponse(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"Malformed HTTP headers\"}");
            closeSock(client);
            return;
        }

        const std::string head_block = raw.substr(0, header_end);
        std::string body = raw.substr(header_end + delim_len);

        std::istringstream hss(head_block);
        std::string request_line;
        std::getline(hss, request_line);
        if (!request_line.empty() && request_line.back() == '\r') request_line.pop_back();

        std::istringstream rls(request_line);
        std::string method, target;
        rls >> method >> target;
        method = toLowerAscii(method);
        const std::string path = normalizePath(target);
        const std::map<std::string, std::string> query = parseQueryParams(target);

        size_t content_length = 0;
        std::string content_type;
        bool expect_continue = false;
        std::string hline;
        while (std::getline(hss, hline))
        {
            if (!hline.empty() && hline.back() == '\r') hline.pop_back();
            const size_t colon = hline.find(':');
            if (colon == std::string::npos) continue;
            const std::string k = toLowerAscii(trimAscii(hline.substr(0, colon)));
            const std::string v = trimAscii(hline.substr(colon + 1));
            if (k == "content-length")
            {
                content_length = static_cast<size_t>(std::strtoull(v.c_str(), nullptr, 10));
            }
            else if (k == "content-type")
            {
                content_type = v;
            }
            else if (k == "expect" && toLowerAscii(v).find("100-continue") != std::string::npos)
            {
                expect_continue = true;
            }
        }

        if (content_length > MAX_BODY_BYTES)
        {
            sendHttpResponse(client, 413, "Payload Too Large", "{\"ok\":false,\"error\":\"Payload exceeds 8 MiB limit\"}");
            closeSock(client);
            return;
        }

        if (expect_continue && body.size() < content_length)
        {
            const char cont[] = "HTTP/1.1 100 Continue\r\n\r\n";
            sendAll(client, cont, sizeof(cont) - 1);
        }

        while (body.size() < content_length)
        {
            const size_t want = (std::min)(sizeof(buf), content_length - body.size());
#if LL_WINDOWS
            int n = recv(client, buf, static_cast<int>(want), 0);
#else
            ssize_t n = recv(client, buf, want, 0);
#endif
            if (n <= 0)
            {
                sendHttpResponse(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"Incomplete request body\"}");
                closeSock(client);
                return;
            }
            body.append(buf, static_cast<size_t>(n));
        }
        if (body.size() > content_length && content_length > 0)
        {
            body.resize(content_length);
        }

        if (method == "options")
        {
            const std::string resp =
                "HTTP/1.1 204 No Content\r\n"
                "Access-Control-Allow-Origin: *\r\n"
                "Access-Control-Allow-Methods: GET, POST, DELETE, OPTIONS\r\n"
                "Access-Control-Allow-Headers: Content-Type\r\n"
                "Connection: close\r\n\r\n";
            sendAll(client, resp.data(), resp.size());
            closeSock(client);
            return;
        }

        if (method == "get" && (path == "/status" || path == "/health" || path == "/"))
        {
            std::lock_guard<std::mutex> lock(gStore.mutex);
            sendHttpResponse(client, 200, "OK", boost::json::serialize(buildStatusObjectLocked()));
            closeSock(client);
            return;
        }

        if (method == "get" && path == "/messages")
        {
            boost::json::array arr;
            U64 rev = 0;
            {
                std::lock_guard<std::mutex> lock(gStore.mutex);
                rev = gStore.revision;
                for (const auto& e : gStore.entries)
                {
                    boost::json::object item;
                    item["id"]           = static_cast<std::uint64_t>(e.id);
                    item["prefix"]       = e.prefix;
                    item["text"]         = e.text;
                    item["color"]        = e.color;
                    item["prefix_color"] = e.prefixColor;
                    item["timestamp_ms"] = static_cast<std::int64_t>(e.timestampMs);
                    item["has_image"]    = e.imageRaw.notNull();
                    item["image_width"]  = e.imageOrigW;
                    item["image_height"] = e.imageOrigH;
                    arr.push_back(std::move(item));
                }
            }
            boost::json::object resp;
            resp["ok"]       = true;
            resp["revision"] = static_cast<std::uint64_t>(rev);
            resp["messages"] = std::move(arr);
            sendHttpResponse(client, 200, "OK", boost::json::serialize(resp));
            closeSock(client);
            return;
        }

        if (method == "get" && path == "/fonts")
        {
            std::string filter_q;
            if (auto it = query.find("q"); it != query.end())
            {
                filter_q = toLowerAscii(trimAscii(it->second));
            }
            bool refresh = false;
            if (auto it = query.find("refresh"); it != query.end())
            {
                const std::string lv = toLowerAscii(it->second);
                refresh = (lv == "1" || lv == "true" || lv == "yes");
            }
            const auto& catalog = getSystemFonts(refresh);

            boost::json::array fonts_arr;
            for (const auto& f : catalog)
            {
                if (!filter_q.empty())
                {
                    if (toLowerAscii(f.name).find(filter_q) == std::string::npos
                        && toLowerAscii(f.file).find(filter_q) == std::string::npos)
                    {
                        continue;
                    }
                }
                boost::json::object item;
                item["name"] = f.name;
                item["file"] = f.file;
                item["path"] = f.path;
                fonts_arr.push_back(std::move(item));
            }

            boost::json::array sizes_arr = { "small", "medium", "large", "xlarge", "huge" };
            boost::json::object presets_obj;
            presets_obj["small"]  = 11;
            presets_obj["medium"] = 14;
            presets_obj["large"]  = 18;
            presets_obj["xlarge"] = 24;
            presets_obj["huge"]   = 30;

            boost::json::object current_obj;
            {
                std::lock_guard<std::mutex> lock(gStore.mutex);
                current_obj["font_size"]   = gStore.fontSize;
                current_obj["font_family"] = gStore.fontFamily;
                current_obj["font_path"]   = gStore.fontPath;
            }

            boost::json::object resp;
            resp["ok"]           = true;
            resp["count"]        = static_cast<std::uint64_t>(fonts_arr.size());
            resp["sizes"]        = std::move(sizes_arr);
            resp["size_presets"] = std::move(presets_obj);
            resp["current"]      = std::move(current_obj);
            resp["fonts"]        = std::move(fonts_arr);
            sendHttpResponse(client, 200, "OK", boost::json::serialize(resp));
            closeSock(client);
            return;
        }

        if (method == "post" && path == "/clear")
        {
            boost::json::object resp;
            {
                std::lock_guard<std::mutex> lock(gStore.mutex);
                gStore.entries.clear();
                gStore.pinnedRaw   = nullptr;
                gStore.pinnedOrigW = 0;
                gStore.pinnedOrigH = 0;
                ++gStore.revision;
                ++gStore.imageRevision;
                resp["ok"]       = true;
                resp["revision"] = static_cast<std::uint64_t>(gStore.revision);
            }
            sendHttpResponse(client, 200, "OK", boost::json::serialize(resp));
            closeSock(client);
            return;
        }

        if (method == "delete" && path == "/image")
        {
            boost::json::object resp;
            {
                std::lock_guard<std::mutex> lock(gStore.mutex);
                gStore.pinnedRaw   = nullptr;
                gStore.pinnedOrigW = 0;
                gStore.pinnedOrigH = 0;
                ++gStore.revision;
                ++gStore.imageRevision;
                resp["ok"]       = true;
                resp["revision"] = static_cast<std::uint64_t>(gStore.revision);
            }
            sendHttpResponse(client, 200, "OK", boost::json::serialize(resp));
            closeSock(client);
            return;
        }

        if (method == "post" && path == "/image")
        {
            const std::string ct_lower = toLowerAscii(content_type);
            const std::string trimmed  = trimAscii(body);
            const bool is_json = ct_lower.find("json") != std::string::npos
                              || (ct_lower.find("image/") == std::string::npos
                                  && ct_lower.find("octet-stream") == std::string::npos
                                  && !trimmed.empty() && trimmed.front() == '{');

            bool clear_req = false;
            bool open_req  = false;
            std::string fit      = "contain";
            std::string position = "top";
            F32 alpha            = 1.0f;
            bool has_fit         = false;
            bool has_pos         = false;
            bool has_alpha       = false;
            std::string mode     = "pinned"; // "pinned" | "append"
            std::string caption;
            S32 req_w = 0;
            S32 req_h = 0;
            DecodedImage dec;
            std::string err;

            if (auto it = query.find("fit"); it != query.end() && validFit(toLowerAscii(it->second)))
            {
                fit = toLowerAscii(it->second);
                has_fit = true;
            }
            if (auto it = query.find("position"); it != query.end() && validPosition(toLowerAscii(it->second)))
            {
                position = toLowerAscii(it->second);
                has_pos = true;
            }
            if (auto it = query.find("alpha"); it != query.end())
            {
                alpha = llclamp(static_cast<F32>(std::strtod(it->second.c_str(), nullptr)), 0.0f, 1.0f);
                has_alpha = true;
            }
            if (auto it = query.find("open"); it != query.end())
            {
                const std::string v = toLowerAscii(it->second);
                open_req = (v == "1" || v == "true" || v == "yes");
            }
            if (auto it = query.find("mode"); it != query.end())
            {
                mode = toLowerAscii(it->second);
            }
            if (auto it = query.find("caption"); it != query.end())
            {
                caption = it->second;
            }
            if (auto it = query.find("width"); it != query.end())
            {
                req_w = llclamp(static_cast<S32>(std::strtol(it->second.c_str(), nullptr, 10)), 16, 1024);
            }
            if (auto it = query.find("height"); it != query.end())
            {
                req_h = llclamp(static_cast<S32>(std::strtol(it->second.c_str(), nullptr, 10)), 16, 1024);
            }

            if (is_json)
            {
                boost::system::error_code ec;
                const boost::json::value doc = boost::json::parse(body, ec);
                if (ec || !doc.is_object())
                {
                    sendHttpResponse(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"Expected JSON object\"}");
                    closeSock(client);
                    return;
                }
                const boost::json::object& obj = doc.as_object();
                if (const boost::json::value* cv = obj.if_contains("clear"); cv && cv->is_bool())
                {
                    clear_req = cv->as_bool();
                }
                if (const boost::json::value* ov = obj.if_contains("open"); ov && ov->is_bool())
                {
                    open_req = ov->as_bool();
                }
                if (const std::string f = toLowerAscii(jsonStr(obj, "fit")); validFit(f))
                {
                    fit = f;
                    has_fit = true;
                }
                if (const std::string p = toLowerAscii(jsonStr(obj, "position")); validPosition(p))
                {
                    position = p;
                    has_pos = true;
                }
                if (double av = 0.0; jsonNumber(obj, "alpha", av))
                {
                    alpha = llclamp(static_cast<F32>(av), 0.0f, 1.0f);
                    has_alpha = true;
                }
                if (const std::string m = toLowerAscii(jsonStr(obj, "mode")); !m.empty())
                {
                    mode = m;
                }
                if (const std::string c = jsonStr(obj, "caption"); !c.empty())
                {
                    caption = c;
                }
                if (double rw = 0.0; jsonNumber(obj, "width", rw))
                {
                    req_w = llclamp(static_cast<S32>(rw), 16, 1024);
                }
                if (double rh = 0.0; jsonNumber(obj, "height", rh))
                {
                    req_h = llclamp(static_cast<S32>(rh), 16, 1024);
                }

                if (!clear_req)
                {
                    const std::string b64   = jsonStr(obj, "image_base64");
                    const std::string fpath = jsonStr(obj, "image_path");
                    const S32 box = (mode == "append") ? 512 : 1024;
                    bool ok = false;
                    if (!b64.empty())
                    {
                        ok = decodeBase64Image(b64, box, box, box, dec, err);
                    }
                    else if (!fpath.empty())
                    {
                        ok = loadImageFromPath(fpath, box, box, box, dec, err);
                    }
                    else
                    {
                        err = "Missing image_base64, image_path, or clear=true";
                    }
                    if (!ok)
                    {
                        boost::json::object resp;
                        resp["ok"]    = false;
                        resp["error"] = err;
                        sendHttpResponse(client, 400, "Bad Request", boost::json::serialize(resp));
                        closeSock(client);
                        return;
                    }
                }
            }
            else
            {
                const S32 box = (mode == "append") ? 512 : 1024;
                if (!decodeImageBytes(body, content_type, box, box, box, dec, err))
                {
                    boost::json::object resp;
                    resp["ok"]    = false;
                    resp["error"] = err;
                    sendHttpResponse(client, 400, "Bad Request", boost::json::serialize(resp));
                    closeSock(client);
                    return;
                }
            }

            boost::json::object resp;
            {
                std::lock_guard<std::mutex> lock(gStore.mutex);
                if (clear_req)
                {
                    gStore.pinnedRaw   = nullptr;
                    gStore.pinnedOrigW = 0;
                    gStore.pinnedOrigH = 0;
                    ++gStore.imageRevision;
                    ++gStore.revision;
                    resp = buildStatusObjectLocked();
                }
                else if (mode == "append")
                {
                    OverlayEntry e;
                    e.id          = gStore.nextId++;
                    e.imageId     = gStore.nextImageId++;
                    e.imageRaw    = dec.raw;
                    e.imageOrigW  = dec.origW;
                    e.imageOrigH  = dec.origH;
                    e.imageReqW   = req_w;
                    e.imageReqH   = req_h;
                    e.text        = caption;
                    e.timestampMs = nowEpochMs();
                    gStore.entries.push_back(std::move(e));
                    trimEntriesLocked();
                    if (open_req)
                    {
                        gStore.hasPendingVisible = true;
                        gStore.pendingVisible    = true;
                    }
                    ++gStore.revision;
                    resp["ok"]         = true;
                    resp["id"]         = static_cast<std::uint64_t>(gStore.entries.back().id);
                    resp["width"]      = dec.origW;
                    resp["height"]     = dec.origH;
                    resp["revision"]   = static_cast<std::uint64_t>(gStore.revision);
                    resp["line_count"] = static_cast<std::uint64_t>(gStore.entries.size());
                }
                else
                {
                    gStore.pinnedRaw   = dec.raw;
                    gStore.pinnedOrigW = dec.origW;
                    gStore.pinnedOrigH = dec.origH;
                    if (has_fit)   gStore.pinnedFit      = fit;
                    if (has_pos)   gStore.pinnedPosition = position;
                    if (has_alpha) gStore.pinnedAlpha    = alpha;
                    if (!caption.empty())
                    {
                        OverlayEntry e;
                        e.id          = gStore.nextId++;
                        e.text        = caption;
                        e.timestampMs = nowEpochMs();
                        gStore.entries.push_back(std::move(e));
                        trimEntriesLocked();
                    }
                    if (open_req)
                    {
                        gStore.hasPendingVisible = true;
                        gStore.pendingVisible    = true;
                    }
                    ++gStore.imageRevision;
                    ++gStore.revision;
                    resp["ok"]       = true;
                    resp["width"]    = dec.origW;
                    resp["height"]   = dec.origH;
                    resp["fit"]      = gStore.pinnedFit;
                    resp["position"] = gStore.pinnedPosition;
                    resp["alpha"]    = static_cast<double>(gStore.pinnedAlpha);
                    resp["revision"] = static_cast<std::uint64_t>(gStore.revision);
                }
            }
            sendHttpResponse(client, 200, "OK", boost::json::serialize(resp));
            closeSock(client);
            return;
        }

        if (method == "post" && (path == "/append" || path == "/set"))
        {
            std::vector<OverlayEntry> items;
            bool open_req = false;
            std::string err;
            if (!parseIncomingItems(content_type, body, items, open_req, err))
            {
                boost::json::object resp;
                resp["ok"]    = false;
                resp["error"] = err;
                sendHttpResponse(client, 400, "Bad Request", boost::json::serialize(resp));
                closeSock(client);
                return;
            }

            boost::json::object resp;
            {
                std::lock_guard<std::mutex> lock(gStore.mutex);
                if (path == "/set")
                {
                    gStore.entries.clear();
                }
                U64 last_id = 0;
                for (auto& item : items)
                {
                    item.id = gStore.nextId++;
                    if (item.imageRaw.notNull())
                    {
                        item.imageId = gStore.nextImageId++;
                    }
                    last_id = item.id;
                    gStore.entries.push_back(std::move(item));
                }
                trimEntriesLocked();
                if (open_req)
                {
                    gStore.hasPendingVisible = true;
                    gStore.pendingVisible    = true;
                }
                ++gStore.revision;
                resp["ok"]         = true;
                resp["id"]         = static_cast<std::uint64_t>(last_id);
                resp["revision"]   = static_cast<std::uint64_t>(gStore.revision);
                resp["line_count"] = static_cast<std::uint64_t>(gStore.entries.size());
            }
            sendHttpResponse(client, 200, "OK", boost::json::serialize(resp));
            closeSock(client);
            return;
        }

        if (method == "post" && path == "/update")
        {
            boost::system::error_code ec;
            const boost::json::value doc = boost::json::parse(body, ec);
            if (ec || !doc.is_object())
            {
                sendHttpResponse(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"Expected JSON object\"}");
                closeSock(client);
                return;
            }
            const boost::json::object& obj = doc.as_object();
            bool has_id = false;
            U64 target_id = 0;
            if (double id_num = 0.0; jsonNumber(obj, "id", id_num) && id_num >= 1.0)
            {
                has_id = true;
                target_id = static_cast<U64>(id_num);
            }
            const bool open_req = obj.if_contains("open") && obj.at("open").is_bool() && obj.at("open").as_bool();

            OverlayEntry img_holder;
            std::string img_err;
            if (!populateEntryImageFromObj(obj, img_holder, img_err))
            {
                boost::json::object resp;
                resp["ok"]    = false;
                resp["error"] = img_err;
                sendHttpResponse(client, 400, "Bad Request", boost::json::serialize(resp));
                closeSock(client);
                return;
            }

            boost::json::object resp;
            {
                std::lock_guard<std::mutex> lock(gStore.mutex);
                OverlayEntry* found = nullptr;
                if (has_id)
                {
                    for (auto& e : gStore.entries)
                    {
                        if (e.id == target_id)
                        {
                            found = &e;
                            break;
                        }
                    }
                }
                else if (!gStore.entries.empty())
                {
                    found = &gStore.entries.back();
                }

                if (!found)
                {
                    OverlayEntry e;
                    e.id          = gStore.nextId++;
                    e.prefix      = jsonStr(obj, "prefix");
                    e.text        = jsonStr(obj, "text");
                    e.color       = jsonStr(obj, "color");
                    e.prefixColor = jsonStr(obj, "prefix_color");
                    e.timestampMs = nowEpochMs();
                    if (img_holder.imageRaw.notNull())
                    {
                        e.imageId    = gStore.nextImageId++;
                        e.imageRaw   = img_holder.imageRaw;
                        e.imageOrigW = img_holder.imageOrigW;
                        e.imageOrigH = img_holder.imageOrigH;
                    }
                    e.imageReqW = img_holder.imageReqW;
                    e.imageReqH = img_holder.imageReqH;
                    gStore.entries.push_back(std::move(e));
                    trimEntriesLocked();
                    found = &gStore.entries.back();
                }
                else
                {
                    if (obj.if_contains("prefix") && obj.at("prefix").is_string())
                        found->prefix = std::string(obj.at("prefix").as_string());
                    if (obj.if_contains("text") && obj.at("text").is_string())
                        found->text = std::string(obj.at("text").as_string());
                    if (obj.if_contains("color") && obj.at("color").is_string())
                        found->color = std::string(obj.at("color").as_string());
                    if (obj.if_contains("prefix_color") && obj.at("prefix_color").is_string())
                        found->prefixColor = std::string(obj.at("prefix_color").as_string());
                    if (img_holder.imageReqW > 0) found->imageReqW = img_holder.imageReqW;
                    if (img_holder.imageReqH > 0) found->imageReqH = img_holder.imageReqH;
                    if (img_holder.imageRaw.notNull())
                    {
                        found->imageId    = gStore.nextImageId++;
                        found->imageRaw   = img_holder.imageRaw;
                        found->imageOrigW = img_holder.imageOrigW;
                        found->imageOrigH = img_holder.imageOrigH;
                    }
                    found->timestampMs = nowEpochMs();
                }

                if (open_req)
                {
                    gStore.hasPendingVisible = true;
                    gStore.pendingVisible    = true;
                }
                ++gStore.revision;
                resp["ok"]       = true;
                resp["id"]       = static_cast<std::uint64_t>(found->id);
                resp["revision"] = static_cast<std::uint64_t>(gStore.revision);
            }
            sendHttpResponse(client, 200, "OK", boost::json::serialize(resp));
            closeSock(client);
            return;
        }

        if (method == "post" && path == "/config")
        {
            boost::system::error_code ec;
            const boost::json::value doc = boost::json::parse(body, ec);
            if (ec || !doc.is_object())
            {
                sendHttpResponse(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"Expected JSON object\"}");
                closeSock(client);
                return;
            }
            const boost::json::object& obj = doc.as_object();

            std::string next_font_size;
            bool has_font_size = false;
            if (const boost::json::value* v = obj.if_contains("font_size"); v != nullptr)
            {
                if (!parseFontSizeSpec(*v, next_font_size))
                {
                    sendHttpResponse(client, 400, "Bad Request",
                        "{\"ok\":false,\"error\":\"Invalid font_size (use small, medium, large, xlarge, huge, or a size 6-72)\"}");
                    closeSock(client);
                    return;
                }
                has_font_size = true;
            }

            std::string next_font_family;
            std::string next_font_path;
            bool has_font_spec = false;
            const boost::json::value* fam_v  = obj.if_contains("font_family");
            if (!fam_v) fam_v = obj.if_contains("font");
            const boost::json::value* path_v = obj.if_contains("font_path");
            if (fam_v || path_v)
            {
                std::string req_fam;
                std::string req_path;
                if (fam_v)
                {
                    if (!fam_v->is_string())
                    {
                        sendHttpResponse(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"font_family must be a string\"}");
                        closeSock(client);
                        return;
                    }
                    req_fam = std::string(fam_v->as_string());
                }
                if (path_v)
                {
                    if (!path_v->is_string())
                    {
                        sendHttpResponse(client, 400, "Bad Request", "{\"ok\":false,\"error\":\"font_path must be a string\"}");
                        closeSock(client);
                        return;
                    }
                    req_path = std::string(path_v->as_string());
                }
                std::string ferr;
                if (!resolveSystemFontRequest(req_fam, req_path, next_font_family, next_font_path, ferr))
                {
                    boost::json::object eresp;
                    eresp["ok"]    = false;
                    eresp["error"] = ferr;
                    sendHttpResponse(client, 400, "Bad Request", boost::json::serialize(eresp));
                    closeSock(client);
                    return;
                }
                has_font_spec = true;
            }

            boost::json::object resp;
            {
                std::lock_guard<std::mutex> lock(gStore.mutex);
                bool dirty = false;
                bool img_dirty = false;
                if (const boost::json::value* v = obj.if_contains("title"); v && v->is_string())
                {
                    gStore.title = std::string(v->as_string());
                    dirty = true;
                }
                if (double op = 0.0; jsonNumber(obj, "opacity", op))
                {
                    gStore.pendingOpacity    = llclamp(static_cast<F32>(op), 0.0f, 1.0f);
                    gStore.hasPendingOpacity = true;
                    dirty = true;
                }
                if (double ml = 0.0; jsonNumber(obj, "max_lines", ml))
                {
                    gStore.maxLines = llclamp(static_cast<U32>(ml), 1u, 1000u);
                    trimEntriesLocked();
                    dirty = true;
                }
                if (const boost::json::value* v = obj.if_contains("visible"); v && v->is_bool())
                {
                    gStore.pendingVisible    = v->as_bool();
                    gStore.hasPendingVisible = true;
                }
                if (const boost::json::value* v = obj.if_contains("click_through"); v && v->is_bool())
                {
                    gStore.pendingClickThrough    = v->as_bool();
                    gStore.hasPendingClickThrough = true;
                }
                if (has_font_size)
                {
                    gStore.fontSize = next_font_size;
                    dirty = true;
                }
                if (has_font_spec)
                {
                    gStore.fontFamily = next_font_family;
                    gStore.fontPath   = next_font_path;
                    dirty = true;
                }
                if (const std::string f = toLowerAscii(jsonStr(obj, "image_fit")); validFit(f))
                {
                    gStore.pinnedFit = f;
                    img_dirty = true;
                }
                if (const std::string p = toLowerAscii(jsonStr(obj, "image_position")); validPosition(p))
                {
                    gStore.pinnedPosition = p;
                    img_dirty = true;
                }
                if (double ia = 0.0; jsonNumber(obj, "image_alpha", ia))
                {
                    gStore.pinnedAlpha = llclamp(static_cast<F32>(ia), 0.0f, 1.0f);
                    img_dirty = true;
                }
                if (img_dirty)
                {
                    ++gStore.imageRevision;
                    dirty = true;
                }
                if (dirty)
                {
                    ++gStore.revision;
                }
                resp = buildStatusObjectLocked();
            }
            sendHttpResponse(client, 200, "OK", boost::json::serialize(resp));
            closeSock(client);
            return;
        }

        sendHttpResponse(client, 404, "Not Found", "{\"ok\":false,\"error\":\"Not found\"}");
        closeSock(client);
    }

    void serverThreadMain(U32 port)
    {
#if LL_WINDOWS
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        {
            std::lock_guard<std::mutex> lock(gServerMutex);
            gLastError = "WSAStartup failed";
            return;
        }
#endif
        SocketType listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listen_sock == kInvalidSock)
        {
            std::lock_guard<std::mutex> lock(gServerMutex);
            gLastError = "socket() failed (" + std::to_string(lastSockErr()) + ")";
#if LL_WINDOWS
            WSACleanup();
#endif
            return;
        }

        int opt = 1;
        setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&opt), sizeof(opt));

        if (!setNonBlocking(listen_sock))
        {
            closeSock(listen_sock);
            std::lock_guard<std::mutex> lock(gServerMutex);
            gLastError = "Failed to mark socket non-blocking";
#if LL_WINDOWS
            WSACleanup();
#endif
            return;
        }

        sockaddr_in addr;
        std::memset(&addr, 0, sizeof(addr));
        addr.sin_family      = AF_INET;
        addr.sin_port        = htons(static_cast<uint16_t>(port));
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK); // Strictly 127.0.0.1 only

        if (bind(listen_sock, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0 ||
            listen(listen_sock, 16) != 0)
        {
            const int err = lastSockErr();
            closeSock(listen_sock);
            {
                std::lock_guard<std::mutex> lock(gServerMutex);
                gLastError = "bind/listen on 127.0.0.1:" + std::to_string(port) + " failed (" + std::to_string(err) + ")";
            }
            LL_WARNS("ExternalOverlay") << "bind/listen failed on 127.0.0.1:" << port << " (err=" << err << ")" << LL_ENDL;
#if LL_WINDOWS
            WSACleanup();
#endif
            return;
        }

        {
            std::lock_guard<std::mutex> lock(gServerMutex);
            gLastError.clear();
        }
        gActivePort.store(port);
        gServerRunning.store(true);
        LL_INFOS("ExternalOverlay") << "Listening on http://127.0.0.1:" << port << "/api/v1/" << LL_ENDL;

        while (!gStopFlag.load() && !LLApp::isExiting())
        {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(listen_sock, &rfds);
            struct timeval tv;
            tv.tv_sec  = 0;
            tv.tv_usec = 100 * 1000;

#if LL_WINDOWS
            int ready = select(0, &rfds, nullptr, nullptr, &tv);
#else
            int ready = select(listen_sock + 1, &rfds, nullptr, nullptr, &tv);
#endif
            if (ready <= 0)
            {
                continue;
            }
            if (FD_ISSET(listen_sock, &rfds))
            {
                sockaddr_in peer;
#if LL_WINDOWS
                int peer_len = sizeof(peer);
#else
                socklen_t peer_len = sizeof(peer);
#endif
                SocketType client = accept(listen_sock, reinterpret_cast<sockaddr*>(&peer), &peer_len);
                if (client != kInvalidSock)
                {
                    handleClient(client);
                }
            }
        }

        gServerRunning.store(false);
        gActivePort.store(0);
        closeSock(listen_sock);
#if LL_WINDOWS
        WSACleanup();
#endif
    }

    void startWithConfig(bool enabled, U32 port)
    {
        gConfiguredEnabled = enabled;
        gConfiguredPort    = port;
        if (!enabled)
        {
            return;
        }
        if (port < 1024 || port > 65535)
        {
            port = DEFAULT_PORT;
        }
        gStopFlag.store(false);
        gServerThread = std::thread(serverThreadMain, port);
    }

    void stopInternal()
    {
        gStopFlag.store(true);
        if (gServerThread.joinable())
        {
            gServerThread.join();
        }
        gServerRunning.store(false);
        gActivePort.store(0);
    }
}

namespace SLExternalOverlayAPI
{
    void start()
    {
        stopInternal();
        const bool enabled = gSavedSettings.getControl("SlipstreamExternalOverlayApiEnabled")
                           ? gSavedSettings.getBOOL("SlipstreamExternalOverlayApiEnabled")
                           : true;
        const U32 port = gSavedSettings.getControl("SlipstreamExternalOverlayPort")
                       ? gSavedSettings.getU32("SlipstreamExternalOverlayPort")
                       : DEFAULT_PORT;
        {
            std::lock_guard<std::mutex> lock(gStore.mutex);
            if (gSavedSettings.getControl("SlipstreamExternalOverlayMaxLines"))
            {
                gStore.maxLines = llclamp(gSavedSettings.getU32("SlipstreamExternalOverlayMaxLines"), 1u, 1000u);
            }
        }
        startWithConfig(enabled, port);
    }

    void stop()
    {
        stopInternal();
    }

    void idle()
    {
        const bool want_enabled = gSavedSettings.getControl("SlipstreamExternalOverlayApiEnabled")
                                ? gSavedSettings.getBOOL("SlipstreamExternalOverlayApiEnabled")
                                : true;
        const U32 want_port = gSavedSettings.getControl("SlipstreamExternalOverlayPort")
                            ? gSavedSettings.getU32("SlipstreamExternalOverlayPort")
                            : DEFAULT_PORT;

        if (want_enabled != gConfiguredEnabled || (want_enabled && want_port != gConfiguredPort))
        {
            stopInternal();
            startWithConfig(want_enabled, want_port);
        }

        bool apply_vis = false;
        bool vis_val = false;
        bool apply_opacity = false;
        F32 opacity_val = 0.75f;
        bool apply_click = false;
        bool click_val = false;
        U64 rev = 0;

        {
            std::lock_guard<std::mutex> lock(gStore.mutex);
            rev = gStore.revision;
            if (gStore.hasPendingVisible)
            {
                apply_vis = true;
                vis_val   = gStore.pendingVisible;
                gStore.hasPendingVisible = false;
            }
            if (gStore.hasPendingOpacity)
            {
                apply_opacity = true;
                opacity_val   = gStore.pendingOpacity;
                gStore.hasPendingOpacity = false;
            }
            if (gStore.hasPendingClickThrough)
            {
                apply_click = true;
                click_val   = gStore.pendingClickThrough;
                gStore.hasPendingClickThrough = false;
            }
        }

        if (apply_opacity)
        {
            gSavedSettings.setF32("SlipstreamExternalOverlayOpacity", opacity_val);
        }
        if (apply_click)
        {
            gSavedSettings.setBOOL("SlipstreamExternalOverlayClickThrough", click_val);
        }
        if (apply_vis)
        {
            SLFloaterExternalOverlay* existing = LLFloaterReg::findTypedInstance<SLFloaterExternalOverlay>("external_overlay");
            if (vis_val)
            {
                if (!existing || !existing->getVisible())
                {
                    LLFloaterReg::showInstance("external_overlay", LLSD(), false);
                }
            }
            else if (existing && existing->getVisible())
            {
                LLFloaterReg::hideInstance("external_overlay");
            }
        }

        SLFloaterExternalOverlay* inst = LLFloaterReg::findTypedInstance<SLFloaterExternalOverlay>("external_overlay");
        if (inst)
        {
            if (apply_opacity) inst->applyExternalOpacity(opacity_val);
            if (apply_click)   inst->applyExternalClickThrough(click_val);
            if (rev != gLastIdleRevision && inst->getVisible())
            {
                inst->onRetainedDirty();
            }
        }
        gLastIdleRevision = rev;

        const bool is_vis = inst && inst->getVisible();
        const F32 cur_op = gSavedSettings.getControl("SlipstreamExternalOverlayOpacity")
                         ? llclamp(gSavedSettings.getF32("SlipstreamExternalOverlayOpacity"), 0.0f, 1.0f)
                         : 0.75f;
        const bool cur_ct = gSavedSettings.getControl("SlipstreamExternalOverlayClickThrough")
                          ? gSavedSettings.getBOOL("SlipstreamExternalOverlayClickThrough")
                          : false;
        {
            std::lock_guard<std::mutex> lock(gStore.mutex);
            gStore.statusVisible      = is_vis;
            gStore.statusOpacity      = cur_op;
            gStore.statusClickThrough = cur_ct;
        }
    }

    bool isRunning()
    {
        return gServerRunning.load();
    }

    U32 activePort()
    {
        return gActivePort.load();
    }

    std::string lastError()
    {
        std::lock_guard<std::mutex> lock(gServerMutex);
        return gLastError;
    }
}

SLFloaterExternalOverlay::SLFloaterExternalOverlay(const LLSD& key)
    : LLFloater(key)
{
}

SLFloaterExternalOverlay::~SLFloaterExternalOverlay()
{
    if (mOutputEditor)
    {
        mOutputEditor->clear();
    }
    mPinnedTexture = nullptr;
    mInlineTextures.clear();
    mCustomFonts.clear();
}

const LLFontGL* SLFloaterExternalOverlay::resolveOverlayFont(const std::string& font_size, const std::string& font_path)
{
    if (mFontResGen != LLFontGL::sResolutionGeneration)
    {
        mCustomFonts.clear();
        mFontResGen = LLFontGL::sResolutionGeneration;
    }

    const F32 pt = fontSizeToPoints(font_size);

    auto fallback_builtin = [&]() -> const LLFontGL*
    {
        if (pt >= 15.0f) return LLFontGL::getFontSansSerifHuge();
        if (pt >= 10.0f) return LLFontGL::getFontSansSerifBig();
        if (pt >= 8.4f)  return LLFontGL::getFontSansSerif();
        return LLFontGL::getFontSansSerifSmall();
    };

    const std::string target_path = font_path.empty() ? (LLFontGL::getFontPathLocal() + "DejaVuSans.ttf") : font_path;
    const std::string key = target_path + "|" + std::to_string(ll_round(pt * 10.0f));
    if (auto it = mCustomFonts.find(key); it != mCustomFonts.end() && it->second)
    {
        return it->second.get();
    }

    auto custom = std::make_unique<LLFontGL>();
    if (!custom->loadFace(target_path, pt, LLFontGL::sVertDPI, LLFontGL::sHorizDPI, false, 0))
    {
        LL_WARNS("ExternalOverlay") << "Failed to load overlay font: " << target_path << LL_ENDL;
        return fallback_builtin();
    }
    custom->generateASCIIglyphs();
    const LLFontGL* raw_ptr = custom.get();
    mCustomFonts[key] = std::move(custom);
    return raw_ptr;
}

bool SLFloaterExternalOverlay::postBuild()
{
    mOutputEditor      = findChild<LLTextEditor>("overlay_output");
    mOpacityLabel      = findChild<LLTextBox>("opacity_label");
    mOpacitySlider     = findChild<LLSliderCtrl>("opacity_slider");
    mClearBtn          = findChild<LLButton>("clear_btn");
    mClickThroughCheck = findChild<LLCheckBoxCtrl>("click_through_cb");

    if (mOutputEditor)
    {
        mOutputEditor->setReadOnly(true);
        mOutputEditor->setWordWrap(true);
        mOutputEditor->setParseURLs(false);
        mOutputEditor->setTabStop(false);
    }

    setAutoFocus(false);
    setIsChrome(true);

    mOpacity = gSavedSettings.getControl("SlipstreamExternalOverlayOpacity")
             ? llclamp(gSavedSettings.getF32("SlipstreamExternalOverlayOpacity"), 0.0f, 1.0f)
             : 0.75f;
    mClickThrough = gSavedSettings.getControl("SlipstreamExternalOverlayClickThrough")
                  ? gSavedSettings.getBOOL("SlipstreamExternalOverlayClickThrough")
                  : false;

    if (mOpacitySlider)
    {
        mOpacitySlider->setValue(mOpacity, false);
        mOpacitySlider->setTabStop(false);
        mOpacitySlider->setCommitCallback([this](LLUICtrl*, const LLSD&) { onOpacitySliderChanged(); });
    }
    if (mClickThroughCheck)
    {
        mClickThroughCheck->setValue(mClickThrough);
        mClickThroughCheck->setTabStop(false);
        mClickThroughCheck->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClickThroughToggled(); });
    }
    if (mClearBtn)
    {
        mClearBtn->setTabStop(false);
        mClearBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClearClicked(); });
    }

    applyClickThroughState();
    syncFromStore(true);
    return true;
}

void SLFloaterExternalOverlay::onOpen(const LLSD& key)
{
    LLFloater::onOpen(key);
    mOpacity = gSavedSettings.getControl("SlipstreamExternalOverlayOpacity")
             ? llclamp(gSavedSettings.getF32("SlipstreamExternalOverlayOpacity"), 0.0f, 1.0f)
             : mOpacity;
    mClickThrough = gSavedSettings.getControl("SlipstreamExternalOverlayClickThrough")
                  ? gSavedSettings.getBOOL("SlipstreamExternalOverlayClickThrough")
                  : mClickThrough;
    if (mOpacitySlider) mOpacitySlider->setValue(mOpacity, false);
    if (mClickThroughCheck) mClickThroughCheck->setValue(mClickThrough);
    applyClickThroughState();
    syncFromStore(true);
}

void SLFloaterExternalOverlay::onClose(bool app_quitting)
{
    if (mRectRestored)
    {
        saveOverlayRect();
    }
    LLFloater::onClose(app_quitting);
}

void SLFloaterExternalOverlay::saveOverlayRect()
{
    if (isMinimized() || isNativePopout() || !getRect().notEmpty())
    {
        return;
    }
    setOpenPositioning(LLFloaterEnums::POSITIONING_RELATIVE);
    storeRectControl();
    if (gSavedSettings.getControl("SlipstreamExternalOverlayRect"))
    {
        gSavedSettings.setRect("SlipstreamExternalOverlayRect", getRect());
    }
}

bool SLFloaterExternalOverlay::applyRectControl()
{
    setCanResize(true);
    bool applied = LLFloater::applyRectControl();
    if (!applied && gSavedSettings.getControl("SlipstreamExternalOverlayRect"))
    {
        const LLRect saved = gSavedSettings.getRect("SlipstreamExternalOverlayRect");
        if (saved.notEmpty())
        {
            S32 min_w = 240;
            S32 min_h = 120;
            getResizeLimits(&min_w, &min_h);
            LLRect target;
            target.setLeftTopAndSize(saved.mLeft, saved.mTop,
                                     llmax(min_w, saved.getWidth()),
                                     llmax(min_h, saved.getHeight()));
            LLFloater::handleReshape(target, true);
            applied = true;
        }
    }
    mRectRestored = true;
    updateLayoutForPinnedImage();
    return applied;
}

void SLFloaterExternalOverlay::handleReshape(const LLRect& new_rect, bool by_user)
{
    LLFloater::handleReshape(new_rect, by_user);
    if (by_user)
    {
        saveOverlayRect();
    }
    updateLayoutForPinnedImage();
}

void SLFloaterExternalOverlay::reshape(S32 width, S32 height, bool called_from_parent)
{
    LLFloater::reshape(width, height, called_from_parent);
    updateLayoutForPinnedImage();
}

void SLFloaterExternalOverlay::updateTitleButtons()
{
    LLFloater::updateTitleButtons();
    if (mClickThrough)
    {
        for (S32 i = 0; i < BUTTON_COUNT; ++i)
        {
            if (mButtons[i])
            {
                mButtons[i]->setVisible(false);
            }
        }
    }
}

F32 SLFloaterExternalOverlay::getCurrentTransparency()
{
    return llclamp(mOpacity, 0.0f, 1.0f);
}

void SLFloaterExternalOverlay::applyExternalOpacity(F32 opacity)
{
    mOpacity = llclamp(opacity, 0.0f, 1.0f);
    if (mOpacitySlider)
    {
        mOpacitySlider->setValue(mOpacity, false);
    }
    onRetainedDirty();
}

void SLFloaterExternalOverlay::applyExternalClickThrough(bool click_through)
{
    if (mClickThrough == click_through)
    {
        return;
    }
    mClickThrough = click_through;
    if (mClickThroughCheck)
    {
        mClickThroughCheck->setValue(mClickThrough);
    }
    applyClickThroughState();
}

void SLFloaterExternalOverlay::onOpacitySliderChanged()
{
    if (!mOpacitySlider) return;
    mOpacity = llclamp(mOpacitySlider->getValueF32(), 0.0f, 1.0f);
    gSavedSettings.setF32("SlipstreamExternalOverlayOpacity", mOpacity);
    onRetainedDirty();
}

void SLFloaterExternalOverlay::onClickThroughToggled()
{
    if (!mClickThroughCheck) return;
    mClickThrough = mClickThroughCheck->getValue().asBoolean();
    gSavedSettings.setBOOL("SlipstreamExternalOverlayClickThrough", mClickThrough);
    applyClickThroughState();
}

void SLFloaterExternalOverlay::onClearClicked()
{
    {
        std::lock_guard<std::mutex> lock(gStore.mutex);
        gStore.entries.clear();
        gStore.pinnedRaw   = nullptr;
        gStore.pinnedOrigW = 0;
        gStore.pinnedOrigH = 0;
        ++gStore.revision;
        ++gStore.imageRevision;
    }
    syncFromStore(true);
}

void SLFloaterExternalOverlay::applyClickThroughState()
{
    setMouseOpaque(!mClickThrough);
    if (mOutputEditor)
    {
        mOutputEditor->setMouseOpaque(!mClickThrough);
    }
    setCanDrag(!mClickThrough);

    for (S32 i = 0; i < 4; ++i)
    {
        if (mResizeBar[i])
        {
            mResizeBar[i]->setVisible(!mClickThrough);
            mResizeBar[i]->setEnabled(!mClickThrough);
        }
        if (mResizeHandle[i])
        {
            mResizeHandle[i]->setVisible(!mClickThrough);
            mResizeHandle[i]->setEnabled(!mClickThrough);
        }
    }
    updateTitleButtons();

    if (mDragHandle)
    {
        mDragHandle->setVisible(!mClickThrough);
    }
    if (mOpacityLabel)
    {
        mOpacityLabel->setVisible(!mClickThrough);
    }
    if (mOpacitySlider)
    {
        mOpacitySlider->setVisible(!mClickThrough);
    }
    if (mClearBtn)
    {
        mClearBtn->setVisible(!mClickThrough);
    }
    if (mClickThroughCheck)
    {
        mClickThroughCheck->setVisible(true);
        mClickThroughCheck->setEnabled(true);
        mClickThroughCheck->setMouseOpaque(true);
    }
    if (mClickThrough)
    {
        releaseFocus();
    }
    updateLayoutForPinnedImage();
    onRetainedDirty();
}

bool SLFloaterExternalOverlay::isInClickThroughCheck(S32 x, S32 y) const
{
    return mClickThroughCheck
        && mClickThroughCheck->getVisible()
        && mClickThroughCheck->getRect().pointInRect(x, y);
}

bool SLFloaterExternalOverlay::handleHover(S32 x, S32 y, MASK mask)
{
    if (!mClickThrough)
    {
        return LLFloater::handleHover(x, y, mask);
    }
    if (isInClickThroughCheck(x, y))
    {
        const LLRect& r = mClickThroughCheck->getRect();
        LLUI::getInstance()->mWindow->setCursor(mClickThroughCheck->getHoverCursor());
        mClickThroughCheck->handleHover(x - r.mLeft, y - r.mBottom, mask);
        return true;
    }
    return false;
}

bool SLFloaterExternalOverlay::handleMouseDown(S32 x, S32 y, MASK mask)
{
    if (!mClickThrough)
    {
        return LLFloater::handleMouseDown(x, y, mask);
    }
    if (isInClickThroughCheck(x, y))
    {
        const LLRect& r = mClickThroughCheck->getRect();
        return mClickThroughCheck->handleMouseDown(x - r.mLeft, y - r.mBottom, mask);
    }
    return false;
}

bool SLFloaterExternalOverlay::handleMouseUp(S32 x, S32 y, MASK mask)
{
    if (!mClickThrough)
    {
        return LLFloater::handleMouseUp(x, y, mask);
    }
    if (isInClickThroughCheck(x, y))
    {
        const LLRect& r = mClickThroughCheck->getRect();
        return mClickThroughCheck->handleMouseUp(x - r.mLeft, y - r.mBottom, mask);
    }
    return false;
}

bool SLFloaterExternalOverlay::handleRightMouseDown(S32 x, S32 y, MASK mask)
{
    if (!mClickThrough)
    {
        return LLFloater::handleRightMouseDown(x, y, mask);
    }
    return false;
}

bool SLFloaterExternalOverlay::handleRightMouseUp(S32 x, S32 y, MASK mask)
{
    if (!mClickThrough)
    {
        return LLFloater::handleRightMouseUp(x, y, mask);
    }
    return false;
}

bool SLFloaterExternalOverlay::handleMiddleMouseDown(S32 x, S32 y, MASK mask)
{
    if (!mClickThrough)
    {
        return LLFloater::handleMiddleMouseDown(x, y, mask);
    }
    return false;
}

bool SLFloaterExternalOverlay::handleMiddleMouseUp(S32 x, S32 y, MASK mask)
{
    if (!mClickThrough)
    {
        return LLFloater::handleMiddleMouseUp(x, y, mask);
    }
    return false;
}

bool SLFloaterExternalOverlay::handleDoubleClick(S32 x, S32 y, MASK mask)
{
    if (!mClickThrough)
    {
        return LLFloater::handleDoubleClick(x, y, mask);
    }
    if (isInClickThroughCheck(x, y))
    {
        const LLRect& r = mClickThroughCheck->getRect();
        return mClickThroughCheck->handleDoubleClick(x - r.mLeft, y - r.mBottom, mask);
    }
    return false;
}

bool SLFloaterExternalOverlay::handleScrollWheel(S32 x, S32 y, S32 clicks)
{
    if (!mClickThrough)
    {
        return LLFloater::handleScrollWheel(x, y, clicks);
    }
    return false;
}

bool SLFloaterExternalOverlay::handleToolTip(S32 x, S32 y, MASK mask)
{
    if (!mClickThrough)
    {
        return LLFloater::handleToolTip(x, y, mask);
    }
    if (isInClickThroughCheck(x, y))
    {
        const LLRect& r = mClickThroughCheck->getRect();
        return mClickThroughCheck->handleToolTip(x - r.mLeft, y - r.mBottom, mask);
    }
    return false;
}

void SLFloaterExternalOverlay::updateLayoutForPinnedImage()
{
    const S32 w = getRect().getWidth();
    const S32 h = getRect().getHeight();
    const S32 content_left   = 6;
    const S32 content_right  = (std::max)(content_left + 1, w - 6);
    const S32 content_bottom = 30;
    const S32 content_top    = (std::max)(content_bottom + 1, h - 22);
    const LLRect full_rect(content_left, content_top, content_right, content_bottom);

    if (mPinnedTexture.isNull() || mPinnedPosition == "background")
    {
        mPinnedDrawRect = full_rect;
        if (mOutputEditor)
        {
            mOutputEditor->setShape(full_rect, false);
            mOutputEditor->setVisible(true);
        }
        return;
    }

    if (mPinnedPosition == "only" || !mHasTextEntries)
    {
        mPinnedDrawRect = full_rect;
        if (mOutputEditor)
        {
            mOutputEditor->setVisible(false);
        }
        return;
    }

    // "top" with active text entries: split content area between pinned image (top) and output log (bottom)
    const S32 ch = content_top - content_bottom;
    const S32 img_h = llclamp(ch / 2, 48, (std::max)(48, ch - 48));
    mPinnedDrawRect = LLRect(content_left, content_top, content_right, content_top - img_h);
    if (mOutputEditor)
    {
        const S32 ed_top = (std::max)(content_bottom + 20, content_top - img_h - 4);
        mOutputEditor->setShape(LLRect(content_left, ed_top, content_right, content_bottom), false);
        mOutputEditor->setVisible(true);
    }
}

void SLFloaterExternalOverlay::drawPinnedImage(const LLRect& area)
{
    if (mPinnedTexture.isNull() || mPinnedOrigW <= 0 || mPinnedOrigH <= 0)
    {
        return;
    }
    if (area.getWidth() <= 0 || area.getHeight() <= 0)
    {
        return;
    }

    const F32 aw = static_cast<F32>(area.getWidth());
    const F32 ah = static_cast<F32>(area.getHeight());
    const F32 iw = static_cast<F32>(mPinnedOrigW);
    const F32 ih = static_cast<F32>(mPinnedOrigH);
    const LLColor4 tint(1.0f, 1.0f, 1.0f, llclamp(mPinnedAlpha, 0.0f, 1.0f));
    LLRectf uv(0.0f, 1.0f, 1.0f, 0.0f);

    S32 dx = area.mLeft;
    S32 dy = area.mBottom;
    S32 dw = area.getWidth();
    S32 dh = area.getHeight();

    if (mPinnedFit == "contain")
    {
        const F32 scale = (std::min)(aw / iw, ah / ih);
        dw = (std::max)(1, ll_round(iw * scale));
        dh = (std::max)(1, ll_round(ih * scale));
        dx = area.mLeft + (area.getWidth() - dw) / 2;
        dy = area.mBottom + (area.getHeight() - dh) / 2;
    }
    else if (mPinnedFit == "cover")
    {
        const F32 area_aspect = aw / ah;
        const F32 img_aspect  = iw / ih;
        if (img_aspect > area_aspect)
        {
            const F32 keep_u = area_aspect / img_aspect;
            const F32 pad_u  = (1.0f - keep_u) * 0.5f;
            uv.set(pad_u, 1.0f, 1.0f - pad_u, 0.0f);
        }
        else if (area_aspect > img_aspect)
        {
            const F32 keep_v = img_aspect / area_aspect;
            const F32 pad_v  = (1.0f - keep_v) * 0.5f;
            uv.set(0.0f, 1.0f - pad_v, 1.0f, pad_v);
        }
    }

    gl_draw_scaled_image(dx, dy, dw, dh, mPinnedTexture.get(), tint, uv);
}

void SLFloaterExternalOverlay::syncFromStore(bool force)
{
    U64 rev = 0;
    U64 img_rev = 0;
    std::string title;
    std::string font_size;
    std::string font_path;
    std::deque<OverlayEntry> snapshot;
    LLPointer<LLImageRaw> pinned_raw;
    S32 pinned_w = 0;
    S32 pinned_h = 0;
    F32 pinned_alpha = 1.0f;
    std::string pinned_fit;
    std::string pinned_pos;
    bool need_entries = false;
    bool need_image = false;

    {
        std::lock_guard<std::mutex> lock(gStore.mutex);
        rev     = gStore.revision;
        img_rev = gStore.imageRevision;
        need_entries = force || !mHasSyncedOnce || rev != mSyncedRevision;
        need_image   = force || !mHasSyncedOnce || img_rev != mSyncedImageRevision;
        if (!need_entries && !need_image)
        {
            return;
        }
        if (need_entries)
        {
            title     = gStore.title;
            font_size = gStore.fontSize;
            font_path = gStore.fontPath;
            snapshot  = gStore.entries;
        }
        if (need_image)
        {
            pinned_raw   = gStore.pinnedRaw;
            pinned_w     = gStore.pinnedOrigW;
            pinned_h     = gStore.pinnedOrigH;
            pinned_alpha = gStore.pinnedAlpha;
            pinned_fit   = gStore.pinnedFit;
            pinned_pos   = gStore.pinnedPosition;
        }
    }

    mHasSyncedOnce = true;

    if (need_image)
    {
        mSyncedImageRevision = img_rev;
        mPinnedAlpha    = pinned_alpha;
        mPinnedFit      = pinned_fit;
        mPinnedPosition = pinned_pos;
        mPinnedOrigW    = pinned_w;
        mPinnedOrigH    = pinned_h;
        if (pinned_raw.notNull())
        {
            mPinnedTexture = LLViewerTextureManager::getLocalTexture(pinned_raw.get(), false);
            if (mPinnedTexture.notNull())
            {
                mPinnedTexture->setBoostLevel(LLGLTexture::BOOST_UI);
            }
        }
        else
        {
            mPinnedTexture = nullptr;
        }
    }

    if (need_entries)
    {
        mSyncedRevision = rev;
        mHasTextEntries = !snapshot.empty();
        updateLayoutForPinnedImage();

        if (!title.empty() && title != getTitle())
        {
            setTitle(title);
        }

        // Prune inline texture cache of any message IDs removed from the buffer.
        for (auto it = mInlineTextures.begin(); it != mInlineTextures.end();)
        {
            const bool alive = std::any_of(snapshot.begin(), snapshot.end(),
                [&](const OverlayEntry& e) { return e.id == it->first && e.imageId == it->second.imageId; });
            if (!alive)
            {
                it = mInlineTextures.erase(it);
            }
            else
            {
                ++it;
            }
        }

        if (mOutputEditor)
        {
            const bool stick_to_end = mOutputEditor->scrolledToEnd() || mOutputEditor->getLength() == 0;
            mOutputEditor->clear();

            const LLFontGL* font = resolveOverlayFont(font_size, font_path);

            if (snapshot.empty())
            {
                if (mPinnedTexture.isNull())
                {
                    LLStyle::Params hint_style;
                    LLColor4 hint_col(0.75f, 0.80f, 0.88f, 0.9f);
                    hint_style.color(hint_col);
                    hint_style.readonly_color(hint_col);
                    hint_style.font(font);
                    hint_style.drop_shadow(LLFontGL::DROP_SHADOW);

                    const U32 port = SLExternalOverlayAPI::activePort();
                    std::string hint;
                    if (port != 0)
                    {
                        hint = llformat("External API Overlay ready on http://127.0.0.1:%u/api/v1/append\n"
                                        "Waiting for text or images (/api/v1/image) from external tools...", (unsigned int)port);
                    }
                    else if (!gSavedSettings.getBOOL("SlipstreamExternalOverlayApiEnabled"))
                    {
                        hint = "External Overlay HTTP API is disabled in Preferences -> Extras.";
                    }
                    else
                    {
                        hint = "External Overlay API could not bind 127.0.0.1: " + SLExternalOverlayAPI::lastError();
                    }
                    mOutputEditor->appendText(hint, false, hint_style);
                }
            }
            else
            {
                bool first_line = true;
                const S32 max_box_w = llclamp(getRect().getWidth() - 32, 120, 320);
                const S32 max_box_h = 240;

                for (const auto& entry : snapshot)
                {
                    bool need_nl = !first_line;
                    first_line = false;

                    if (!entry.prefix.empty())
                    {
                        LLColor4 pcol(0.45f, 0.85f, 1.0f, 1.0f);
                        parseHexColor(entry.prefixColor, pcol);
                        LLStyle::Params pstyle;
                        pstyle.color(pcol);
                        pstyle.readonly_color(pcol);
                        pstyle.font(font);
                        pstyle.drop_shadow(LLFontGL::DROP_SHADOW);
                        mOutputEditor->appendText(entry.prefix + " ", need_nl, pstyle);
                        need_nl = false;
                    }

                    if (!entry.text.empty())
                    {
                        LLColor4 tcol(1.0f, 1.0f, 1.0f, 1.0f);
                        parseHexColor(entry.color, tcol);
                        LLStyle::Params tstyle;
                        tstyle.color(tcol);
                        tstyle.readonly_color(tcol);
                        tstyle.font(font);
                        tstyle.drop_shadow(LLFontGL::DROP_SHADOW);
                        mOutputEditor->appendText(entry.text, need_nl, tstyle);
                        need_nl = false;
                    }

                    if (entry.imageRaw.notNull() && entry.imageOrigW > 0 && entry.imageOrigH > 0)
                    {
                        auto& cached = mInlineTextures[entry.id];
                        if (cached.tex.isNull() || cached.imageId != entry.imageId)
                        {
                            cached.imageId = entry.imageId;
                            cached.origW   = entry.imageOrigW;
                            cached.origH   = entry.imageOrigH;
                            cached.tex     = LLViewerTextureManager::getLocalTexture(entry.imageRaw.get(), false);
                            if (cached.tex.notNull())
                            {
                                cached.tex->setBoostLevel(LLGLTexture::BOOST_UI);
                            }
                        }

                        if (cached.tex.notNull())
                        {
                            S32 disp_w = cached.origW;
                            S32 disp_h = cached.origH;
                            if (entry.imageReqW > 0 && entry.imageReqH > 0)
                            {
                                disp_w = entry.imageReqW;
                                disp_h = entry.imageReqH;
                            }
                            else if (entry.imageReqW > 0)
                            {
                                const F32 scale = static_cast<F32>(entry.imageReqW) / static_cast<F32>(cached.origW);
                                disp_w = entry.imageReqW;
                                disp_h = (std::max)(1, ll_round(static_cast<F32>(cached.origH) * scale));
                            }
                            else if (entry.imageReqH > 0)
                            {
                                const F32 scale = static_cast<F32>(entry.imageReqH) / static_cast<F32>(cached.origH);
                                disp_h = entry.imageReqH;
                                disp_w = (std::max)(1, ll_round(static_cast<F32>(cached.origW) * scale));
                            }
                            else
                            {
                                const F32 scale = llmin(1.0f, llmin(static_cast<F32>(max_box_w) / static_cast<F32>(cached.origW),
                                                                    static_cast<F32>(max_box_h) / static_cast<F32>(cached.origH)));
                                disp_w = (std::max)(1, ll_round(static_cast<F32>(cached.origW) * scale));
                                disp_h = (std::max)(1, ll_round(static_cast<F32>(cached.origH) * scale));
                            }

                            if (!entry.text.empty() || !entry.prefix.empty())
                            {
                                LLStyle::Params nl_style;
                                nl_style.font(font);
                                mOutputEditor->appendLineBreakSegment(nl_style);
                            }
                            else if (need_nl)
                            {
                                LLStyle::Params nl_style;
                                nl_style.font(font);
                                mOutputEditor->appendLineBreakSegment(nl_style);
                            }

                            LLPointer<LLUIImage> ui_img = new OverlayUIImage(
                                llformat("overlay_inline_%llu", (unsigned long long)entry.imageId),
                                cached.tex, disp_w, disp_h);
                            LLStyle::Params img_style;
                            img_style.font(font);
                            img_style.image(ui_img);
                            mOutputEditor->appendImageSegment(img_style);
                        }
                    }
                }
            }

            if (stick_to_end)
            {
                mOutputEditor->endOfDoc();
            }
        }
    }

    updateLayoutForPinnedImage();
    onRetainedDirty();
}

void SLFloaterExternalOverlay::draw()
{
    syncFromStore(false);

    if (mOutputEditor && mOutputEditor->getTransparencyType() != TT_ACTIVE)
    {
        mOutputEditor->setTransparencyType(TT_ACTIVE);
    }
    if (mClickThroughCheck && mClickThroughCheck->getTransparencyType() != TT_ACTIVE)
    {
        mClickThroughCheck->setTransparencyType(TT_ACTIVE);
    }

    const LLRect local = getLocalRect();
    if (mOpacity > 0.01f)
    {
        gl_rect_2d(local.mLeft, local.mTop, local.mRight, local.mBottom,
                   LLColor4(0.06f, 0.07f, 0.09f, mOpacity));
        if (!mClickThrough)
        {
            gl_rect_2d(local.mLeft, local.mTop, local.mRight, local.mBottom,
                       LLColor4(1.0f, 1.0f, 1.0f, mOpacity * 0.22f), false);
        }
    }

    if (mPinnedTexture.notNull())
    {
        drawPinnedImage(mPinnedDrawRect);
    }

    if (mClickThroughCheck && mClickThroughCheck->getVisible() && (mClickThrough || mOpacity < 0.45f))
    {
        LLRect cr = mClickThroughCheck->getRect();
        cr.stretch(3, 2);
        gl_rect_2d(cr.mLeft, cr.mTop, cr.mRight, cr.mBottom,
                   LLColor4(0.06f, 0.07f, 0.09f, (std::max)(mOpacity, 0.55f)));
    }

    LLFloater::draw();
}
