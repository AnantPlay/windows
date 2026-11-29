# AnantPlay for Windows' update check (AnantPlay.exe starts it at each launch, in the background).
# Fetches the newest release's windows-update.txt; when it names a newer AnantPlay that this runtime can run, downloads
# that release's AnantPlay-Windows.apk to <data>\update, checks its SHA-256, and AnantPlay.exe uses it from the next
# launch. A release that needs a newer runtime is told once instead: that takes the new installer.
# At most one check in 6 hours. ANANTPLAY_UPDATE_URL points it at another folder of release files (to test).
param([string]$Data, [string]$Current, [int]$Level)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'   # Windows PowerShell's progress bar makes downloads many times slower
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$base = if ($env:ANANTPLAY_UPDATE_URL) { $env:ANANTPLAY_UPDATE_URL } else { 'https://github.com/AnantPlay/windows/releases/latest/download' }
$dir = Join-Path $Data 'update'
New-Item -ItemType Directory -Force $dir | Out-Null
$checked = Join-Path $dir 'checked'
if (-not $env:ANANTPLAY_UPDATE_URL -and (Test-Path $checked) -and ((Get-Date) - (Get-Item $checked).LastWriteTime).TotalHours -lt 6) { exit }

try { $text = (Invoke-WebRequest -UseBasicParsing -TimeoutSec 30 "$base/windows-update.txt").Content }
catch { "AnantPlay update: no answer from $base"; exit }
if ($text -is [byte[]]) { $text = [Text.Encoding]::UTF8.GetString($text) }
Set-Content $checked ''
$v = @{}
foreach ($line in $text -split "`n") { if ($line -match '^(\w+)=([0-9a-fA-F.]+)') { $v[$Matches[1]] = $Matches[2] } }
if (-not $v.version -or "$($v.sha256)".Length -ne 64) { 'AnantPlay update: the release has no usable windows-update.txt'; exit }
if ([version]$v.version -le [version]$Current) { exit }
if ([int]$v.runtime -gt $Level) {
    "AnantPlay update: $($v.version) needs a newer AnantPlay for Windows (runtime $($v.runtime), this one is $Level)"
    $told = Join-Path $dir 'told'
    if ((Test-Path $told) -and (Get-Content $told) -eq $v.version) { exit }
    Set-Content $told $v.version
    (New-Object -ComObject WScript.Shell).Popup("AnantPlay $($v.version) needs a new AnantPlay for Windows.`n`nDownload AnantPlay-Windows-Setup.exe from github.com/AnantPlay/windows/releases and run it.", 0, 'AnantPlay', 64) | Out-Null
    exit
}
$new = Join-Path $dir 'new.apk'
try { Invoke-WebRequest -UseBasicParsing -TimeoutSec 600 "$base/AnantPlay-Windows.apk" -OutFile $new }
catch { Remove-Item -Force -ErrorAction SilentlyContinue $new; "AnantPlay update: the download failed: $_"; exit }
if ((Get-FileHash -Algorithm SHA256 $new).Hash -ne $v.sha256.ToUpper()) {
    Remove-Item -Force $new; 'AnantPlay update: the download does not match its checksum'; exit
}
Move-Item -Force $new (Join-Path $dir 'AnantPlay.apk')
Set-Content -NoNewline (Join-Path $dir 'version') $v.version
"AnantPlay update: $($v.version) is ready, used from the next launch"
