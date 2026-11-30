# AnantPlay for Windows

**AnantPlay on Windows PCs, as a real Windows program.** No emulator and no virtual machine: AnantPlay runs on
[Win.apk](https://github.com/israel2176/win.apk), which runs Android apps directly on Windows.

> **Early days.** Win.apk itself is beta software, so expect rough edges. A release carries the version of the
> AnantPlay it contains.

## What's inside

One program, `AnantPlay`, that opens straight into AnantPlay:

- **AnantPlay**, the same app as on Android TV and phones ([AnantPlay/android](https://github.com/AnantPlay/android)).
- **The Win.apk runtime**, built from this repository, installed with it. Nothing else to install.
- **WARP for Windows.** AnantPlay's WARP helper is a Linux program on Android, which Windows cannot run. This build
  carries a Windows build of the same helper, and the web pages go through WARP the same way the player does.

## Requirements

- **Windows 10 or 11, 64-bit** (Intel or AMD).
- **Microsoft Edge WebView2 Runtime.** Windows 11 and most Windows 10 PCs already have it; otherwise get it from
  [Microsoft](https://developer.microsoft.com/microsoft-edge/webview2/).

## Install

1. Download `AnantPlay-Windows-Setup.exe` from [Releases](https://github.com/AnantPlay/windows/releases) and run it.
   No administrator rights are needed.
2. **Allow it once.** The installer is not signed (that needs a paid certificate), so Windows may say *Windows protected
   your PC*. Click **More info**, then **Run anyway**.
3. **The first start is slow** (up to a minute) while AnantPlay prepares itself. After that it starts quickly.

**Updating:** AnantPlay itself updates on its own. At start it looks for a newer AnantPlay, fetches it in the
background and uses it from the next start. Only when a release needs a newer Windows program (a message tells you)
do you download and run the new `AnantPlay-Windows-Setup.exe`. Your settings, history and sources stay either way
(they live in `%LOCALAPPDATA%\AnantPlay`).

## Building

The [AnantPlay for Windows](.github/workflows/anantplay.yml) workflow builds everything on GitHub's Windows runners:
Win.apk's runtime (the steps of Win.apk's own release workflow), then `anantplay/build.sh`, then the installer
(`anantplay/anantplay.iss`, Inno Setup). It installs the result on the runner, starts it and keeps screenshots and the
log. Run it with an AnantPlay version (empty: the newest) and tick *release* to publish
`AnantPlay-Windows-Setup.exe` plus the two files installed copies update from, `AnantPlay-Windows.apk` and
`windows-update.txt`. To build by hand on Windows, follow [windows/README.md](windows/README.md) for the runtime, then
run the same steps in an MSYS2 CLANG64 shell.

- `anantplay/launcher.c` is `AnantPlay.exe`: it starts the runtime with the APK (or a newer one it fetched), data in
  `%LOCALAPPDATA%\AnantPlay\data`, log in `%LOCALAPPDATA%\AnantPlay\anantplay.log`, and points WebView2 at the
  runtime's proxy relay (`runtime/java/android/webkit/WinApkProxyRelay.java`) so AnantPlay can move its pages between
  WARP and a direct connection.
- The update check is `AnantPlay.exe --update` (in `launcher.c`, on WinHTTP), started in the background at each
  launch, at most one check in 6 hours. It is not a PowerShell script: a launcher that started PowerShell with
  `-ExecutionPolicy Bypass` was taken away by Kaspersky as it was written to disk. Raise `RUNTIME_LEVEL` in
  `launcher.c` when an APK starts to need something new from the runtime: installed copies then ask for the new
  installer instead of updating the APK.
- `.github/workflows/anantplay-trial.yml` boots an AnantPlay release on a Win.apk release in CI, for a quick look
  without a build.

## Problems

- **Something in AnantPlay itself** (a site, the player, subtitles): open an issue on
  [AnantPlay/android](https://github.com/AnantPlay/android/issues).
- **Something about the Windows program** (it won't start, the window, keyboard, WARP on Windows): open an issue
  [here](https://github.com/AnantPlay/windows/issues), with your Windows version and the end of the log.

## Based on Win.apk

This is a fork of [Win.apk](https://github.com/israel2176/win.apk), itself an unofficial Windows port of
[Mac.apk](https://github.com/kksimp/Mac.apk). It is not an official build of either and is not endorsed by either
project; their names and logos belong to them ([TRADEMARKS.md](TRADEMARKS.md)). Their code is used here under the
[AGPL-3.0](LICENSE), and so is everything this fork adds. Third-party components and their licenses are listed in
[THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt). Win.apk's own documentation is in [docs](docs) and
[windows/README.md](windows/README.md).
