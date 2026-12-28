// AnantPlay.exe: starts Win.apk's runtime (bin\winapk-runtime.exe, next to this program) with AnantPlay's APK, its data
// in %LOCALAPPDATA%\AnantPlay\data and everything it prints in %LOCALAPPDATA%\AnantPlay\anantplay.log.
//
// The APK is the one installed next to this program, or a newer one an earlier launch fetched (update\AnantPlay.apk):
// AnantPlay updates itself without a new installer unless a release needs a newer runtime. The update check is this
// program again (AnantPlay.exe --update <data> <version>), in the background, on WinHTTP: an update check that started
// PowerShell with -ExecutionPolicy Bypass made antivirus programs (Kaspersky) take AnantPlay.exe away as it was written.
// Build: clang -O2 -municode -mwindows -DANANTPLAY_VERSION=L\"2.26.0\" launcher.c launcher.res
//        -lws2_32 -lwinhttp -lbcrypt -lshell32 -o AnantPlay.exe
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <winhttp.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#ifndef ANANTPLAY_VERSION
#define ANANTPLAY_VERSION L"0"  // the version of the APK installed with this program (anantplay/build.sh passes it)
#endif
#define RUNTIME_LEVEL 1         // raise when an APK starts to need something new from the runtime installed with it
#define UPDATE_BASE L"https://github.com/AnantPlay/windows/releases/latest/download"

// a.b.c compared as numbers: <0, 0, >0
static int vercmp(const wchar_t *a, const wchar_t *b) {
    int x[3] = {0, 0, 0}, y[3] = {0, 0, 0};
    swscanf(a, L"%d.%d.%d", &x[0], &x[1], &x[2]);
    swscanf(b, L"%d.%d.%d", &y[0], &y[1], &y[2]);
    for (int i = 0; i < 3; i++) if (x[i] != y[i]) return x[i] - y[i];
    return 0;
}

// A small text file's first line, or "".
static void slurp(const wchar_t *path, wchar_t *out, size_t n) {
    out[0] = 0;
    FILE *f = _wfopen(path, L"r");
    if (!f) return;
    if (!fgetws(out, (int) n, f)) out[0] = 0;
    fclose(f);
    out[wcscspn(out, L"\r\n ")] = 0;
}

// Writes `text` (ASCII) as the whole file.
static BOOL spit(const wchar_t *path, const char *text) {
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    DWORD done;
    BOOL ok = WriteFile(f, text, (DWORD) strlen(text), &done, NULL);
    CloseHandle(f);
    return ok;
}

static BOOL exists(const wchar_t *path) { return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES; }

// Starts `cmd` with no console window; its output goes to `log` (may be NULL). Returns at once.
static BOOL start(wchar_t *cmd, HANDLE log) {
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    if (log) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = si.hStdError = log;
    }
    if (!CreateProcessW(NULL, cmd, NULL, NULL, log != NULL, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) return FALSE;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return TRUE;
}

// A free port on this PC, or 0.
static int freePort(void) {
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w)) return 0;
    int port = 0, n = sizeof(struct sockaddr_in);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s != INVALID_SOCKET && !bind(s, (struct sockaddr *) &a, sizeof a) && !getsockname(s, (struct sockaddr *) &a, &n))
        port = ntohs(a.sin_port);
    if (s != INVALID_SOCKET) closesocket(s);
    WSACleanup();
    return port;
}

static void say(HANDLE log, const wchar_t *fmt, ...) {
    wchar_t w[2048];
    char u[4096];
    va_list a;
    va_start(a, fmt);
    _vsnwprintf(w, 2047, fmt, a);
    va_end(a);
    w[2047] = 0;
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof u, NULL, NULL);
    DWORD done;
    if (log && n > 1) WriteFile(log, u, n - 1, &done, NULL);
}

// ---- the update check ---------------------------------------------------------------------------------------------

// Where a download goes: into memory (up to cap bytes) or a file, with its SHA-256 when `hash` is set.
typedef struct {
    char *buf;
    DWORD len, cap;
    HANDLE file;
    BCRYPT_HASH_HANDLE hash;
} Sink;

// GETs `url` (http or https; redirects are followed, as GitHub's release downloads need) into `sink`. TRUE when the
// server answered 200 and the whole body arrived.
static BOOL fetch(const wchar_t *url, DWORD timeoutMs, Sink *sink) {
    wchar_t host[256], path[2048], extra[2048];
    URL_COMPONENTS u = {sizeof u};
    u.lpszHostName = host;
    u.dwHostNameLength = 256;
    u.lpszUrlPath = path;
    u.dwUrlPathLength = 2048;
    u.lpszExtraInfo = extra;
    u.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(url, 0, 0, &u)) return FALSE;
    if (wcslen(path) + wcslen(extra) >= 2048) return FALSE;
    wcscat(path, extra);
    BOOL ok = FALSE;
    HINTERNET s = WinHttpOpen(L"AnantPlay", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                              WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = s ? WinHttpConnect(s, host, u.nPort, 0) : NULL;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                         u.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0)
                    : NULL;
    if (r) {
        WinHttpSetTimeouts(r, 15000, 15000, 30000, (int) timeoutMs);
        DWORD status = 0, size = sizeof status;
        if (WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(r, NULL) &&
            WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                                &status, &size, WINHTTP_NO_HEADER_INDEX) &&
            status == 200) {
            static char chunk[64 * 1024];
            DWORD got, done, length = 0, total = 0;
            size = sizeof length;
            BOOL sized = WinHttpQueryHeaders(r, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                                             WINHTTP_HEADER_NAME_BY_INDEX, &length, &size, WINHTTP_NO_HEADER_INDEX);
            ok = TRUE;
            while (ok) {
                if (!WinHttpReadData(r, chunk, sizeof chunk, &got)) { ok = FALSE; break; }
                if (got == 0) {  // the end, or cut off half way: WinHTTP says the same for both
                    ok = !sized || total == length;
                    break;
                }
                total += got;
                if (sink->hash && BCryptHashData(sink->hash, (PUCHAR) chunk, got, 0)) ok = FALSE;
                if (sink->file) {
                    if (!WriteFile(sink->file, chunk, got, &done, NULL) || done != got) ok = FALSE;
                } else if (sink->len + got > sink->cap) {
                    ok = FALSE;  // a windows-update.txt is a few lines: anything bigger is not one
                } else {
                    memcpy(sink->buf + sink->len, chunk, got);
                    sink->len += got;
                }
            }
        }
        WinHttpCloseHandle(r);
    }
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    return ok;
}

// fetch, up to 6 times: a download host has several addresses, and one that is dead on this network failed the whole
// request when it came first. The next lookup gives them in another order.
static BOOL fetchRetry(const wchar_t *url, DWORD timeoutMs, Sink *sink) {
    for (int left = 5; !fetch(url, timeoutMs, sink); left--) {
        if (left == 0) return FALSE;
        Sleep(3000);
        sink->len = 0;  // from the start again
        if (sink->file) {
            SetFilePointer(sink->file, 0, NULL, FILE_BEGIN);
            SetEndOfFile(sink->file);
        }
        UCHAR half[32];
        if (sink->hash) BCryptFinishHash(sink->hash, half, sizeof half, 0);  // a reusable hash: this empties it
    }
    return TRUE;
}

// The value of `key=` in windows-update.txt (hex digits and dots only), or "".
static void field(const char *text, const char *key, char *out, size_t n) {
    out[0] = 0;
    size_t k = strlen(key);
    for (const char *line = text; *line;) {
        if (!strncmp(line, key, k) && line[k] == '=') {
            size_t i = 0;
            for (const char *v = line + k + 1; i + 1 < n && (isxdigit((unsigned char) *v) || *v == '.'); v++)
                out[i++] = *v;
            out[i] = 0;
            return;
        }
        const char *next = strchr(line, '\n');
        if (!next) return;
        line = next + 1;
    }
}

// AnantPlay.exe --update <data> <current version>: fetches the newest release's windows-update.txt; when it names a
// newer AnantPlay that this runtime can run, downloads that release's AnantPlay-Windows.apk to <data>\update, checks its
// SHA-256, and the next launch uses it. A release that needs a newer runtime is told once instead: that takes the new
// installer. At most one check in 6 hours. ANANTPLAY_UPDATE_URL points it at another folder of release files (to test).
static int update(const wchar_t *data, const wchar_t *current) {
    HANDLE log = GetStdHandle(STD_OUTPUT_HANDLE);
    if (log == INVALID_HANDLE_VALUE) log = NULL;
    wchar_t base[1024], dir[MAX_PATH], checked[MAX_PATH], told[MAX_PATH], fresh[MAX_PATH], apk[MAX_PATH],
        verFile[MAX_PATH], url[1200];
    BOOL testing = GetEnvironmentVariableW(L"ANANTPLAY_UPDATE_URL", base, 1024) > 0;
    if (!testing) wcscpy(base, UPDATE_BASE);
    swprintf(dir, MAX_PATH, L"%ls\\update", data);
    swprintf(checked, MAX_PATH, L"%ls\\checked", dir);
    swprintf(told, MAX_PATH, L"%ls\\told", dir);
    swprintf(fresh, MAX_PATH, L"%ls\\new.apk", dir);
    swprintf(apk, MAX_PATH, L"%ls\\AnantPlay.apk", dir);
    swprintf(verFile, MAX_PATH, L"%ls\\version", dir);
    CreateDirectoryW(dir, NULL);

    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!testing && GetFileAttributesExW(checked, GetFileExInfoStandard, &a)) {
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        ULONGLONG t = ((ULONGLONG) now.dwHighDateTime << 32 | now.dwLowDateTime) -
                      ((ULONGLONG) a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime);
        if (t < 6ULL * 3600 * 10000000) return 0;
    }

    char text[8192];
    Sink txt = {text, 0, sizeof text - 1, NULL, NULL};
    swprintf(url, 1200, L"%ls/windows-update.txt", base);
    if (!fetchRetry(url, 30000, &txt)) {
        say(log, L"AnantPlay update: no answer from %ls\r\n", base);
        return 0;
    }
    text[txt.len] = 0;
    spit(checked, "");
    char version[32], runtime[16], sha[80];
    field(text, "version", version, sizeof version);
    field(text, "runtime", runtime, sizeof runtime);
    field(text, "sha256", sha, sizeof sha);
    if (!version[0] || strlen(sha) != 64) {
        say(log, L"AnantPlay update: the release has no usable windows-update.txt\r\n");
        return 0;
    }
    wchar_t v[32];
    MultiByteToWideChar(CP_ACP, 0, version, -1, v, 32);
    if (vercmp(v, current) <= 0) return 0;
    if (atoi(runtime) > RUNTIME_LEVEL) {
        say(log, L"AnantPlay update: %ls needs a newer AnantPlay for Windows (runtime %hs, this one is %d)\r\n", v,
            runtime, RUNTIME_LEVEL);
        wchar_t was[32];
        slurp(told, was, 32);
        if (!wcscmp(was, v)) return 0;
        spit(told, version);
        wchar_t msg[512];
        swprintf(msg, 512, L"AnantPlay %ls needs a new AnantPlay for Windows.\n\nDownload AnantPlay-Windows-Setup.exe "
                 L"from github.com/AnantPlay/windows/releases and run it.", v);
        MessageBoxW(NULL, msg, L"AnantPlay", MB_OK | MB_ICONINFORMATION);
        return 0;
    }

    BCRYPT_ALG_HANDLE alg = NULL;
    Sink file = {NULL, 0, 0, CreateFileW(fresh, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL), NULL};
    if (file.file == INVALID_HANDLE_VALUE || BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) ||
        BCryptCreateHash(alg, &file.hash, NULL, 0, NULL, 0, BCRYPT_HASH_REUSABLE_FLAG)) {
        say(log, L"AnantPlay update: could not start the download (error %lu)\r\n", GetLastError());
        if (file.file != INVALID_HANDLE_VALUE) CloseHandle(file.file);
        if (alg) BCryptCloseAlgorithmProvider(alg, 0);
        DeleteFileW(fresh);
        return 0;
    }
    swprintf(url, 1200, L"%ls/AnantPlay-Windows.apk", base);
    BOOL got = fetchRetry(url, 600000, &file);
    CloseHandle(file.file);
    UCHAR digest[32];
    BOOL hashed = !BCryptFinishHash(file.hash, digest, sizeof digest, 0);
    BCryptDestroyHash(file.hash);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!got || !hashed) {
        DeleteFileW(fresh);
        DeleteFileW(checked);  // the next launch tries again, not the one 6 hours from now
        say(log, L"AnantPlay update: the download failed\r\n");
        return 0;
    }
    char hex[65];
    for (int i = 0; i < 32; i++) sprintf(hex + 2 * i, "%02x", digest[i]);
    if (_stricmp(hex, sha)) {
        DeleteFileW(fresh);
        say(log, L"AnantPlay update: the download does not match its checksum\r\n");
        return 0;
    }
    if (!MoveFileExW(fresh, apk, MOVEFILE_REPLACE_EXISTING) || !spit(verFile, version)) {
        say(log, L"AnantPlay update: could not keep the download (error %lu)\r\n", GetLastError());
        return 0;
    }
    say(log, L"AnantPlay update: %ls is ready, used from the next launch\r\n", v);
    return 0;
}

// ---- the launch -----------------------------------------------------------------------------------------------------

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR args, int show) {
    (void) inst; (void) prev; (void) args; (void) show;
    int argc = 0;
    wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv && argc == 4 && !wcscmp(argv[1], L"--update")) return update(argv[2], argv[3]);

    wchar_t self[MAX_PATH], dir[MAX_PATH], local[MAX_PATH], data[MAX_PATH], appData[MAX_PATH], logFile[MAX_PATH];
    if (!GetModuleFileNameW(NULL, self, MAX_PATH)) return 70;
    wcscpy(dir, self);
    *wcsrchr(dir, L'\\') = 0;
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH)) return 71;
    swprintf(data, MAX_PATH, L"%ls\\AnantPlay", local);
    swprintf(appData, MAX_PATH, L"%ls\\data", data);
    swprintf(logFile, MAX_PATH, L"%ls\\anantplay.log", data);
    CreateDirectoryW(data, NULL);
    CreateDirectoryW(appData, NULL);

    // The log: everything the runtime and the app print. Started over once it passes 20 MB.
    SECURITY_ATTRIBUTES inherit = {sizeof inherit, NULL, TRUE};
    HANDLE log = CreateFileW(logFile, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &inherit,
                             OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    LARGE_INTEGER size;
    if (log != INVALID_HANDLE_VALUE && GetFileSizeEx(log, &size) && size.QuadPart > 20LL * 1024 * 1024) {
        CloseHandle(log);
        log = CreateFileW(logFile, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, &inherit,
                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    }
    if (log == INVALID_HANDLE_VALUE) log = NULL;

    // A window the shape of a PC screen: the runtime fits it to the screen and remembers what the user makes of it.
    // Kept if already set (to experiment).
    if (!GetEnvironmentVariableW(L"WINAPK_PHONE_SIZE", NULL, 0)) SetEnvironmentVariableW(L"WINAPK_PHONE_SIZE", L"1280x720");

    // The web pages' proxy. WebView2 takes one for good when it starts, and AnantPlay changes its pages' way out whenever
    // WARP starts, stops or skips a site: so WebView2 goes through a relay in the runtime (WinApkProxyRelay) that passes
    // each connection to WARP or straight out, as AnantPlay last said. Your own network never goes through it.
    int port = freePort();
    if (port) {
        wchar_t v[16], browser[512];
        swprintf(v, 16, L"%d", port);
        swprintf(browser, 512, L"--proxy-server=http://127.0.0.1:%d --proxy-bypass-list=<local>;localhost;127.0.0.0/8;"
                 L"10.0.0.0/8;172.16.0.0/12;192.168.0.0/16;169.254.0.0/16;*.local", port);
        SetEnvironmentVariableW(L"WINAPK_WEBVIEW_PROXY_PORT", v);
        SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", browser);
    }

    // A newer APK fetched by an earlier launch is the one to run. One that is not newer than the installed one (a new
    // AnantPlay for Windows was installed over this one) is thrown away. Both are named AnantPlay.apk: the runtime
    // keeps an app's identity (its data, its taskbar button) by the APK's file name.
    wchar_t apk[MAX_PATH], upApk[MAX_PATH], upVer[MAX_PATH], version[64];
    swprintf(apk, MAX_PATH, L"%ls\\AnantPlay.apk", dir);
    swprintf(upApk, MAX_PATH, L"%ls\\update\\AnantPlay.apk", data);
    swprintf(upVer, MAX_PATH, L"%ls\\update\\version", data);
    slurp(upVer, version, 64);
    if (version[0] && exists(upApk) && vercmp(version, ANANTPLAY_VERSION) > 0) {
        wcscpy(apk, upApk);
        say(log, L"AnantPlay: using the updated APK %ls (installed: %ls)\r\n", version, ANANTPLAY_VERSION);
    } else {
        if (version[0]) { DeleteFileW(upApk); DeleteFileW(upVer); }
        wcscpy(version, ANANTPLAY_VERSION);
    }

    // The update check: this program again, in the background. ANANTPLAY_UPDATE=0 turns it off.
    wchar_t off[8] = L"";
    GetEnvironmentVariableW(L"ANANTPLAY_UPDATE", off, 8);
    if (off[0] != L'0') {
        wchar_t cmd[2048];
        swprintf(cmd, 2048, L"\"%ls\" --update \"%ls\" %ls", self, data, version);
        if (!start(cmd, log)) say(log, L"AnantPlay: no update check (error %lu)\r\n", GetLastError());
    }

    // The runtime. It shows the running copy instead when AnantPlay is already open.
    wchar_t cmd[2048];
    swprintf(cmd, 2048, L"\"%ls\\bin\\winapk-runtime.exe\" --apk \"%ls\" --data \"%ls\"", dir, apk, appData);
    say(log, L"AnantPlay %ls: starting %ls\r\n", version, cmd);
    if (!start(cmd, log)) {
        DWORD e = GetLastError();
        say(log, L"AnantPlay: could not start the runtime (error %lu)\r\n", e);
        wchar_t msg[1024];
        swprintf(msg, 1024, L"AnantPlay could not start (error %lu).\n\nThe log is %ls", e, logFile);
        MessageBoxW(NULL, msg, L"AnantPlay", MB_OK | MB_ICONERROR);
        return 74;
    }
    return 0;
}
