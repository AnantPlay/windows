// AnantPlay.exe: starts Win.apk's runtime (bin\winapk-runtime.exe, next to this program) with AnantPlay's APK, its data
// in %LOCALAPPDATA%\AnantPlay\data and everything it prints in %LOCALAPPDATA%\AnantPlay\anantplay.log.
//
// The APK is the one installed next to this program, or a newer one an earlier launch fetched (update\AnantPlay.apk):
// AnantPlay updates itself without a new installer (update.ps1) unless a release needs a newer runtime.
// Build: clang -O2 -municode -mwindows -DANANTPLAY_VERSION=L\"2.26.0\" launcher.c launcher.res -lws2_32 -o AnantPlay.exe
#define WIN32_LEAN_AND_MEAN
#include <winsock2.h>
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <wchar.h>

#ifndef ANANTPLAY_VERSION
#define ANANTPLAY_VERSION L"0"  // the version of the APK installed with this program (anantplay/build.sh passes it)
#endif
#define RUNTIME_LEVEL 1         // raise when an APK starts to need something new from the runtime installed with it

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

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR args, int show) {
    (void) inst; (void) prev; (void) args; (void) show;
    wchar_t dir[MAX_PATH], local[MAX_PATH], data[MAX_PATH], appData[MAX_PATH], logFile[MAX_PATH];
    if (!GetModuleFileNameW(NULL, dir, MAX_PATH)) return 70;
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

    // The update check, in the background (update.ps1). ANANTPLAY_UPDATE=0 turns it off.
    wchar_t off[8] = L"";
    GetEnvironmentVariableW(L"ANANTPLAY_UPDATE", off, 8);
    if (off[0] != L'0') {
        wchar_t cmd[2048];
        swprintf(cmd, 2048, L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"%ls\\update.ps1\" "
                 L"\"%ls\" %ls %d", dir, data, version, RUNTIME_LEVEL);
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
