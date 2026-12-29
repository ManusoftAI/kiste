# Installs the Kiste on Windows 10 or 11, for the logged-in user only. In a PowerShell window:
#
#   irm https://raw.githubusercontent.com/ManusoftAI/kiste/main/install.ps1 | iex
#
# It gets the code into the folder kiste in your user folder (KISTE_HOME = somewhere else), Python and the packages. Then it asks what it has to
# know, see kiste/setup.py. No administrator is needed, except once for the firewall: Windows asks then. Run it again to change an answer.
# Options: & ([scriptblock]::Create((irm <the address above>))) --yes --name Anna        or from the folder: .\install.ps1 --help
# This file only has plain ASCII: PowerShell 5 reads it with the letters of the country.

$GitVersion = '2.56.1.2'   # of MinGit, only for a computer without Git
$GitFrom = 'https://github.com/git-for-windows/git/releases/download/v2.56.1.windows.2'
$GitSum = 'e9a9cad9be796c049d2bf709aadb728d85615011675b8e0c67548bda66f30d28'

function Install-Kiste {
  $ErrorActionPreference = 'Stop'
  $ProgressPreference = 'SilentlyContinue'   # the bar of PowerShell 5 makes a download many times slower
  $repo = if ($env:KISTE_REPO) { $env:KISTE_REPO } else { 'https://github.com/ManusoftAI/kiste' }
  [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor 3072   # TLS 1.2, for an old PowerShell

  function Say($text) { if ($env:KISTE_WINDOW -eq '1') { Write-Host "* $text"; return }; Write-Host ''; Write-Host '  * ' -ForegroundColor DarkYellow -NoNewline; Write-Host $text }
  function Need($what) { if ($LASTEXITCODE) { throw "$what did not work, see above. Try again, it goes on where it stopped" } }

  if ([Environment]::OSVersion.Version.Build -lt 17763) { throw 'Windows 10 (1809) or newer is needed' }
  if (-not [Environment]::Is64BitProcess) { throw 'a 64-bit PowerShell is needed' }
  if ($env:PROCESSOR_ARCHITECTURE -ne 'AMD64') { throw 'so far this only works on a computer with a processor of Intel or AMD' }
  if ($env:USERNAME -eq "$env:COMPUTERNAME`$") { throw 'please run this as your normal user' }

  Write-Host ''
  Write-Host '  Kiste' -NoNewline; Write-Host '  100% organic open source. No wake word added.' -ForegroundColor DarkGray

  if ($PSScriptRoot -and (Test-Path "$PSScriptRoot\kiste\server.py")) { $home_ = $PSScriptRoot }
  elseif ($env:KISTE_HOME) { $home_ = $env:KISTE_HOME }
  else { $home_ = Join-Path $env:USERPROFILE 'kiste' }
  $tools = Join-Path $env:LOCALAPPDATA 'Kiste'
  $env:Path = "$env:USERPROFILE\.local\bin;$env:Path;$tools\git\cmd"

  if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
    Say 'Git, it gets the Kiste and later its updates'
    New-Item -ItemType Directory -Force $tools | Out-Null
    $zip = Join-Path $tools 'git.zip'
    Invoke-WebRequest -UseBasicParsing "$GitFrom/MinGit-$GitVersion-64-bit.zip" -OutFile $zip
    if ((Get-FileHash $zip -Algorithm SHA256).Hash -ne $GitSum) { Remove-Item $zip; throw 'the download of Git is damaged, please try again' }
    $new = Join-Path $tools 'git.new'
    if (Test-Path $new) { Remove-Item -Recurse -Force $new }
    New-Item -ItemType Directory $new | Out-Null
    & "$env:SystemRoot\System32\tar.exe" -xf $zip -C $new   # Expand-Archive takes minutes for it
    Need 'Unpacking Git'
    Rename-Item $new 'git'
    Remove-Item $zip
  }

  if (-not (Test-Path "$home_\kiste\server.py")) {
    if ((Test-Path $home_) -and (Get-ChildItem -Force $home_ | Select-Object -First 1)) {
      throw "$home_ already holds something else. Choose another folder:  `$env:KISTE_HOME = '...'"
    }
    Say "Getting the Kiste into $home_"
    # The certificates of Windows, for company networks. And the files as they are, also at the ends of the lines
    git clone -q -c http.sslBackend=schannel -c core.autocrlf=false $repo $home_
    Need 'Getting the Kiste'
  }
  Set-Location $home_
  # An older one that is there already cannot ask in a window
  if ($env:KISTE_WINDOW -eq '1' -and -not (Select-String -Quiet KISTE_WINDOW kiste\terminal.py)) {
    Say 'The Kiste here is an older one, it gets the update'
    if (Test-Path .venv\Scripts\python.exe) { .\.venv\Scripts\python.exe -m kiste update }
    if (-not (Select-String -Quiet KISTE_WINDOW kiste\terminal.py)) { throw "$home_ holds an older Kiste, and its update did not work. In a terminal: kiste update" }
  }
  New-Item -ItemType Directory -Force data | Out-Null

  $env:UV_SYSTEM_CERTS = '1'
  if (-not (Get-Command uv -ErrorAction SilentlyContinue)) {
    Say 'uv, it gets Python and the packages'
    Invoke-WebRequest -UseBasicParsing https://astral.sh/uv/install.ps1 -OutFile data\uv-install.ps1
    powershell -NoProfile -ExecutionPolicy Bypass -File data\uv-install.ps1
    Need 'uv'
  }
  Say 'Python and packages, this can take a few minutes'
  uv sync -q --frozen --no-dev --python 3.12
  Need 'Python and packages'

  if ($env:KISTE_WINDOW -eq '1') { return }   # the app goes on: client/desktop/src/installer.rs

  $env:PYTHONUTF8 = '1'
  $options = @($args)
  if ([Console]::IsInputRedirected -and $options -notcontains '--yes') { $options = @('--yes') + $options }   # nobody can answer
  .\.venv\Scripts\python.exe -m kiste setup @options
}

try { Install-Kiste @args } catch { Write-Host ''; Write-Host 'ERROR: ' -ForegroundColor Red -NoNewline; Write-Host $_.Exception.Message; if ($env:KISTE_WINDOW -eq '1') { exit 1 } }
