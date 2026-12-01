# CardLink for Windows – creates a "CardLink" shortcut (Start menu + desktop) that opens the
# CardLink web interface of your Cardputer Zero in its own window (Microsoft Edge or Google Chrome).
#
# CardLink für Windows – legt eine Verknüpfung „CardLink“ (Startmenü + Desktop) an, die die
# Weboberfläche deines Cardputer Zero in einem eigenen Fenster öffnet (Edge oder Chrome).
#
# Usage / Aufruf:  double-click Install-CardLink.cmd
#                  or: powershell -ExecutionPolicy Bypass -File Install-CardLink.ps1 [-Address 192.168.1.50] [-Port 8822] [-Token xyz] [-Uninstall]

param(
    [string]$Address,
    [int]$Port = 8822,
    [string]$Token,
    [switch]$Uninstall
)

$ErrorActionPreference = 'Stop'
$de = (Get-Culture).TwoLetterISOLanguageName -eq 'de'
function T([string]$deText, [string]$enText) { if ($de) { $deText } else { $enText } }

$appDir = Join-Path $env:LOCALAPPDATA 'CardLink'
$links = @(
    (Join-Path ([Environment]::GetFolderPath('Programs')) 'CardLink.lnk'),
    (Join-Path ([Environment]::GetFolderPath('Desktop')) 'CardLink.lnk')
)

if ($Uninstall) {
    foreach ($l in $links) { if (Test-Path $l) { Remove-Item $l -Force } }
    if (Test-Path $appDir) { Remove-Item $appDir -Recurse -Force }
    Write-Host (T 'CardLink wurde entfernt.' 'CardLink has been removed.')
    exit 0
}

# Browser suchen (Edge ist bei Windows dabei) / find a browser (Edge ships with Windows)
$candidates = @(
    "${env:ProgramFiles(x86)}\Microsoft\Edge\Application\msedge.exe",
    "$env:ProgramFiles\Microsoft\Edge\Application\msedge.exe",
    "$env:ProgramFiles\Google\Chrome\Application\chrome.exe",
    "${env:ProgramFiles(x86)}\Google\Chrome\Application\chrome.exe",
    "$env:LOCALAPPDATA\Google\Chrome\Application\chrome.exe"
)
$browser = $candidates | Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $browser) {
    Write-Host (T 'Weder Microsoft Edge noch Google Chrome gefunden.' 'Neither Microsoft Edge nor Google Chrome was found.') -ForegroundColor Red
    exit 1
}

if (-not $Address) { $Address = Read-Host (T 'Adresse des Cardputers (z. B. 192.168.1.50)' 'Address of the Cardputer (e.g. 192.168.1.50)') }
$Address = $Address.Trim()
if (-not $Address) { Write-Host (T 'Keine Adresse angegeben.' 'No address given.') -ForegroundColor Red; exit 1 }
if (-not $Token) { $Token = Read-Host (T 'Token (auf dem Cardputer: cat ~/.config/cardlink/token)' 'Token (on the Cardputer: cat ~/.config/cardlink/token)') }
$Token = $Token.Trim()

# Verbindung prüfen / check the connection
$hostPart = if ($Address.Contains(':')) { "[$Address]" } else { $Address }
$base = "http://${hostPart}:$Port"
try {
    $info = Invoke-RestMethod -Uri "$base/api/info" -Headers @{ 'X-Token' = $Token } -TimeoutSec 6
    Write-Host ((T 'Verbunden mit' 'Connected to') + " $($info.name) (CardLink $($info.version))") -ForegroundColor Green
} catch {
    Write-Host ((T 'Warnung: Cardputer nicht erreichbar oder Token falsch' 'Warning: Cardputer not reachable or wrong token') + " – $($_.Exception.Message)") -ForegroundColor Yellow
    Write-Host (T 'Die Verknüpfung wird trotzdem angelegt.' 'The shortcut is created anyway.')
}

New-Item -ItemType Directory -Force -Path $appDir | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'cardlink.ico') (Join-Path $appDir 'cardlink.ico') -Force

# Eigenes Browser-Profil: hält das Token getrennt und öffnet sauber als App-Fenster
# Separate browser profile: keeps the token apart and opens cleanly as an app window
$profileDir = Join-Path $appDir 'browser-profile'
$url = "$base/#t=$([uri]::EscapeDataString($Token))"
$arguments = "--app=`"$url`" --user-data-dir=`"$profileDir`" --no-first-run"

$shell = New-Object -ComObject WScript.Shell
foreach ($l in $links) {
    $s = $shell.CreateShortcut($l)
    $s.TargetPath = $browser
    $s.Arguments = $arguments
    $s.IconLocation = (Join-Path $appDir 'cardlink.ico')
    $s.Description = 'CardLink – Cardputer Zero'
    $s.WorkingDirectory = $appDir
    $s.Save()
}

Write-Host ''
Write-Host (T 'Fertig: „CardLink“ liegt im Startmenü und auf dem Desktop.' 'Done: "CardLink" is in the Start menu and on the desktop.') -ForegroundColor Green
Write-Host (T "Entfernen: Install-CardLink.cmd -Uninstall" "Remove: Install-CardLink.cmd -Uninstall")
