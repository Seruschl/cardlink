# CardLink for Windows – creates a "CardLink" shortcut (Start menu + desktop) that opens the
# CardLink web interface of your Cardputer Zero in its own window (Microsoft Edge or Google Chrome).
#
# CardLink für Windows – legt eine Verknüpfung „CardLink“ (Startmenü + Desktop) an, die die
# Weboberfläche deines Cardputer Zero in einem eigenen Fenster öffnet (Edge oder Chrome).
#
# Usage / Aufruf:  double-click Install-CardLink.cmd
#                  or: powershell -ExecutionPolicy Bypass -File Install-CardLink.ps1 [-Address "192.168.1.50 192.168.1.51"] [-Port 8822] [-Token xyz] [-Uninstall]
#
# Several addresses are possible (e.g. one per SD card / system): the shortcut opens start.html,
# which opens the first Cardputer that answers. "CardLink – Adresse ändern" edits the list.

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
$editLink = Join-Path ([Environment]::GetFolderPath('Programs')) (T 'CardLink – Adresse ändern.lnk' 'CardLink – change address.lnk')

if ($Uninstall) {
    foreach ($l in ($links + $editLink)) { if (Test-Path $l) { Remove-Item $l -Force } }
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

if (-not $Address) { $Address = Read-Host (T 'Adresse(n) des Cardputers, mehrere mit Leerzeichen (z. B. 192.168.1.50 192.168.1.51)' 'Address(es) of the Cardputer, several separated by spaces (e.g. 192.168.1.50 192.168.1.51)') }
$Address = $Address.Trim()
if (-not $Address) { Write-Host (T 'Keine Adresse angegeben.' 'No address given.') -ForegroundColor Red; exit 1 }
if (-not $Token) { $Token = Read-Host (T 'Token (auf dem Cardputer: cat ~/.config/cardlink/token)' 'Token (on the Cardputer: cat ~/.config/cardlink/token)') }
$Token = $Token.Trim()

$hosts = @($Address -split '[\s,;]+' | Where-Object { $_ })

# Verbindung prüfen / check the connections
foreach ($h in $hosts) {
    $hostPart = if ($h.Contains(':')) { $h } else { "${h}:$Port" }
    try {
        $info = Invoke-RestMethod -Uri "http://$hostPart/api/info" -Headers @{ 'X-Token' = $Token } -TimeoutSec 4
        Write-Host ("$h – " + (T 'verbunden mit' 'connected to') + " $($info.name) (CardLink $($info.version))") -ForegroundColor Green
    } catch {
        Write-Host ("$h – " + (T 'gerade nicht erreichbar oder Token falsch' 'not reachable right now or wrong token')) -ForegroundColor Yellow
    }
}

New-Item -ItemType Directory -Force -Path $appDir | Out-Null
Copy-Item (Join-Path $PSScriptRoot 'cardlink.ico') (Join-Path $appDir 'cardlink.ico') -Force
Copy-Item (Join-Path $PSScriptRoot 'start.html') (Join-Path $appDir 'start.html') -Force

# Eigenes Browser-Profil: hält Token und Adressliste getrennt und öffnet sauber als App-Fenster
# Separate browser profile: keeps token and address list apart and opens cleanly as an app window
$profileDir = Join-Path $appDir 'browser-profile'
$startUrl = 'file:///' + ((Join-Path $appDir 'start.html') -replace '\\', '/')
$hash = 'hosts=' + (($hosts | ForEach-Object { [uri]::EscapeDataString($_) }) -join ',') +
        "&port=$Port&t=$([uri]::EscapeDataString($Token))"
function Make-Link([string]$path, [string]$urlHash) {
    $s = $shell.CreateShortcut($path)
    $s.TargetPath = $browser
    $s.Arguments = "--app=`"$startUrl#$urlHash`" --user-data-dir=`"$profileDir`" --no-first-run"
    $s.IconLocation = (Join-Path $appDir 'cardlink.ico')
    $s.Description = 'CardLink – Cardputer Zero'
    $s.WorkingDirectory = $appDir
    $s.Save()
}

$shell = New-Object -ComObject WScript.Shell
foreach ($l in $links) { Make-Link $l $hash }
Make-Link $editLink 'edit'

Write-Host ''
Write-Host (T 'Fertig: „CardLink“ liegt im Startmenü und auf dem Desktop.' 'Done: "CardLink" is in the Start menu and on the desktop.') -ForegroundColor Green
Write-Host (T 'CardLink öffnet die erste Adresse, die antwortet. Adressen ändern: Startmenü → „CardLink – Adresse ändern“.' 'CardLink opens the first address that answers. Change addresses: Start menu → "CardLink – change address".')
Write-Host (T "Entfernen: Install-CardLink.cmd -Uninstall" "Remove: Install-CardLink.cmd -Uninstall")
