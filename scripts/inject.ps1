# Injects a9cheat.dll into the game on Windows, starting the game through Steam
# first if it is not running yet. Build with build.ps1 before the first run.

$ErrorActionPreference = 'Stop'

$root     = Split-Path -Parent $PSScriptRoot
$injector = "$root\build\injector\Release\a9inject.exe"
$dll      = "$root\build\cheat\Release\a9cheat.dll"

$appId         = 1815780
$gameName      = 'Asphalt9_Steam_x64_rtl'
$launchTimeout = 240

function Stop-WithError([string]$message) {
    Write-Host "[-] $message" -ForegroundColor Red
    exit 1
}

function Test-GameRunning {
    [bool](Get-Process -Name $gameName -ErrorAction SilentlyContinue)
}

foreach ($file in $injector, $dll) {
    if (-not (Test-Path -LiteralPath $file)) {
        Stop-WithError "Missing: $file (run .\scripts\build.ps1 first)"
    }
}

if (-not (Test-GameRunning)) {
    Write-Host "[*] Launching appid $appId..."
    try {
        Start-Process "steam://rungameid/$appId"
    } catch {
        Stop-WithError "Could not start the game through Steam: $_"
    }

    Write-Host "[*] Waiting up to $launchTimeout s for $gameName.exe..."
    $deadline = (Get-Date).AddSeconds($launchTimeout)
    while (-not (Test-GameRunning)) {
        if ((Get-Date) -ge $deadline) {
            Stop-WithError "$gameName.exe did not start within $launchTimeout s"
        }
        Start-Sleep -Seconds 2
    }
}

# The injector writes a9inject_log.txt to the current directory.
Push-Location -LiteralPath $root
try {
    & $injector "$gameName.exe" $dll
    $injectorExit = $LASTEXITCODE
} finally {
    Pop-Location
}
if ($injectorExit) {
    Stop-WithError "Injection failed (exit $injectorExit) - see $root\a9inject_log.txt. On 'access denied', run this as Administrator."
}

# The DLL needs a moment to install its hooks and log the result.
Start-Sleep -Seconds 2
$debugLog = Join-Path ([IO.Path]::GetTempPath()) 'a9cheat_debug.txt'
if (Test-Path -LiteralPath $debugLog) {
    Write-Host "[+] Debug log: $debugLog (last 15 lines)"
    Get-Content -LiteralPath $debugLog -Tail 15
} else {
    Write-Warning "$debugLog not found yet - check it again once the menu appears"
}
