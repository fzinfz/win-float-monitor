@echo off
rem git-upload.bat - upload build\win-float-monitor.exe to GitHub as a release asset.
rem
rem Usage:
rem   git-upload.bat              # tag from kVersion in src\config.h (e.g. v0.1.3)
rem   git-upload.bat v0.1.4       # explicit release tag
rem
rem Auth: GITHUB_TOKEN if set, otherwise the token cached by Git Credential Manager
rem for https://github.com (no gh CLI needed). Optional GITHUB_REPO=owner/repo.
rem Creates the release if the tag does not have one yet; replaces an existing
rem win-float-monitor.exe asset so the script can be re-run safely.

setlocal EnableDelayedExpansion
cd /d "%~dp0"
set "ROOT=%~dp0"
set "EXE=%~dp0build\win-float-monitor.exe"
set "TAG=%~1"

if not exist "%EXE%" (
    echo [FAIL] "%EXE%" not found - run build.bat first.
    exit /b 1
)

rem --- token: GITHUB_TOKEN if set, else read from Git Credential Manager ---
set "CREDOUT="
set "GIT_TERMINAL_PROMPT=0"
if not defined GITHUB_TOKEN (
    set "CREDIN=%TEMP%\wfm-cred-in-%RANDOM%.txt"
    set "CREDOUT=%TEMP%\wfm-cred-out-%RANDOM%.txt"
    > "!CREDIN!" echo protocol=https
    >> "!CREDIN!" echo host=github.com
    >> "!CREDIN!" echo.
    git credential fill < "!CREDIN!" > "!CREDOUT!" 2>nul
    del "!CREDIN!" >nul 2>&1
)

powershell -NoProfile -ExecutionPolicy Bypass -Command "$root = '%ROOT%'; $exePath = '%EXE%'; $tagArg = '%TAG%'; $credOut = '%CREDOUT%'; $s = Get-Content -Raw -LiteralPath '%~f0'; iex (($s -split '(?m)^#---PS---$')[1])"
exit /b %ERRORLEVEL%

#---PS---
$ErrorActionPreference = 'Stop'
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
$assetName = 'win-float-monitor.exe'
$token = $env:GITHUB_TOKEN

if (-not $token -and $credOut -and (Test-Path -LiteralPath $credOut)) {
    $line = Get-Content -LiteralPath $credOut | Where-Object { $_ -like 'password=*' } | Select-Object -First 1
    if ($line) { $token = $line.Substring('password='.Length) }
    Remove-Item -LiteralPath $credOut -Force -ErrorAction SilentlyContinue
}
if (-not $token) {
    Write-Host '[FAIL] no GitHub token - set GITHUB_TOKEN or configure Git Credential Manager for https://github.com'
    exit 1
}

$repo = $env:GITHUB_REPO
if (-not $repo) {
    $remote = (& git -C $root remote get-url origin).Trim()
    if ($remote -match 'github\.com[:/]([^/]+)/([^/]+?)(?:\.git)?$') {
        $repo = "$($Matches[1])/$($Matches[2])"
    }
}
if (-not $repo) {
    Write-Host '[FAIL] cannot determine owner/repo from origin remote'
    exit 1
}

$tag = $tagArg
if (-not $tag) {
    $cfg = Get-Content -Raw -LiteralPath (Join-Path $root 'src\config.h')
    if ($cfg -match 'kVersion\s*(\[\s*\])?\s*=\s*L?"([^"]+)"') { $tag = $Matches[2] }
}
if (-not $tag) {
    Write-Host '[FAIL] cannot determine release tag - pass it as argument (e.g. git-upload.bat v0.1.3)'
    exit 1
}

$hdr = @{
    Authorization              = "Bearer $token"
    Accept                     = 'application/vnd.github+json'
    'User-Agent'               = 'win-float-monitor-upload'
    'X-GitHub-Api-Version'     = '2022-11-28'
}
$api = "https://api.github.com/repos/$repo"

try {
    $rel = Invoke-RestMethod -Uri "$api/releases/tags/$tag" -Headers $hdr
} catch {
    $code = 0
    if ($_.Exception.Response) { $code = [int]$_.Exception.Response.StatusCode }
    if ($code -ne 404) { throw }
    $payload = @{ tag_name = $tag; name = $tag; draft = $false; prerelease = $false } | ConvertTo-Json
    $rel = Invoke-RestMethod -Uri "$api/releases" -Headers $hdr -Method Post -Body $payload -ContentType 'application/json'
    Write-Host "[OK] created release $tag"
}

foreach ($a in @($rel.assets)) {
    if ($a.name -eq $assetName) {
        Invoke-RestMethod -Uri $a.url -Headers $hdr -Method Delete
        Write-Host "[OK] deleted old $assetName"
    }
}

$uploadUrl = ($rel.upload_url -split '\{')[0] + '?name=' + [Uri]::EscapeDataString($assetName)
$asset = Invoke-RestMethod -Uri $uploadUrl -Headers $hdr -Method Post -ContentType 'application/x-msdownload' -Body ([IO.File]::ReadAllBytes($exePath))
Write-Host "[OK] uploaded $assetName ($($asset.size) bytes) to release $tag"
Write-Host $asset.browser_download_url
