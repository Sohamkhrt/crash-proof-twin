# One command: builds the game (first run), boots/refreshes the QNX ECU stack in WSL, starts the bridge, opens the browser.
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
if (-not (Test-Path "$root\game\dist\index.html")) {
    Push-Location "$root\game"
    if (-not (Test-Path node_modules)) { npm install --no-audit --no-fund }
    npm run build
    Pop-Location
}
$wslRoot = (wsl -d Ubuntu -- wslpath -a ($root -replace '\\','/')).Trim()
Start-Job { Start-Sleep 14; Start-Process 'http://localhost:8080' } | Out-Null
wsl -d Ubuntu -- bash "$wslRoot/scripts/apex_start.sh"
