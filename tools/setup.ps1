# One-click setup for the MechWarrior 3 static recompilation.
# Run it by double-clicking Setup.cmd in the repo folder; the README's "Step by
# step" is the same thing by hand, command for command.
#
# It unpacks your MechWarrior 3 disc into game\, builds the function catalog,
# lifts it to C, builds the 32-bit host and leaves a shortcut. Each step is
# skipped when its output already exists (-Force redoes them). Everything it
# does goes to setup.log.
#
#   -GameDir <the disc's drive, a folder holding MW3.iso/.mdf, the image itself,
#             or an installed copy>   skip the question (-Game, -Disc work too)
#   -Yes      answer yes to every install question
#
# The toolkit is ..\pcrecomp (..\tools if that is where it is; PCRECOMP
# overrides both). Under recomp-launcher (RECOMP_LAUNCHER=1) it never waits
# for Enter, and exit code 0 means the shortcut is there.
param([switch]$Force, [switch]$Yes, [Alias('Game', 'Disc')][string]$GameDir = "")
$Disc = $GameDir

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Toolkit = $env:PCRECOMP
if (-not $Toolkit) {
  $Toolkit = Join-Path (Split-Path -Parent $Root) 'pcrecomp'
  $old = Join-Path (Split-Path -Parent $Root) 'tools'
  if (-not (Test-Path $Toolkit) -and (Test-Path (Join-Path $old 'runtime\native32'))) { $Toolkit = $old }
}
$T = Join-Path $Toolkit 'tools'
$Log = Join-Path $Root 'setup.log'
Set-Location $Root
function Log($t) { try { Add-Content -Path $Log -Value $t -Encoding UTF8 -ErrorAction Stop } catch {} }
Log "==== setup $(Get-Date -Format s)"

function Say($t, $c = 'Gray') { Write-Host $t -ForegroundColor $c; Log $t }
function Step($n, $t) { Write-Host ""; Say "[$n/6] $t" 'Cyan' }
function Pause-End { if (-not $Yes -and $env:RECOMP_LAUNCHER -ne '1') { Read-Host "Press Enter to close" | Out-Null } }
function Fail($t) {
  Say "" ; Say "Setup stopped: $t" 'Red'
  Say "The details are in $Log. Fix that and run Setup.cmd again; finished steps are skipped." 'Yellow'
  Pause-End; exit 1
}
trap { Fail "$_" }
function Ask($q) { if ($Yes) { Say "$q yes"; return $true }; $a = Read-Host "$q [Y/n]"; return -not ($a -match '^[nN]') }   # Enter = yes
function Refresh-Path {
  $env:Path = [Environment]::GetEnvironmentVariable('Path', 'Machine') + ';' + [Environment]::GetEnvironmentVariable('Path', 'User')
}
# Run a program with its output in the log. Windows PowerShell turns a native
# program's stderr into errors, so 'Stop' is off while it runs.
function Exec([string[]]$cmd) {
  $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
  $rest = @($cmd | Select-Object -Skip 1)   # @(): a one-element slice would splat as characters
  & $cmd[0] @rest 2>&1 | ForEach-Object { Log "$_" }
  $code = $LASTEXITCODE
  $ErrorActionPreference = $old
  return $code
}
function Run($what, [string[]]$cmd) {
  Say "  $what..."
  $code = Exec $cmd
  if ($code -ne 0) { Fail "$what failed (exit code $code)." }
}

if ($env:RECOMP_LAUNCHER -ne '1') { Clear-Host }
Say "MechWarrior 3 - static recompilation setup" 'White'
Say "You need your MechWarrior 3 CD (in a drive, or as an ISO/MDF image) and about 3 GB free."
Say "The function catalog, the lift and the build take 20 to 40 minutes, once."

# ---------------------------------------------------------------- tools
Step 1 "Checking the tools the pipeline needs"
# A Python that answers "Python 3.x". The Store's placeholder "python" (the
# one that opens the Store) answers nothing, so asking is the reliable test.
function Find-Python {
  foreach ($c in @(@('py', '-3'), @('python'), @('python3'))) {
    if (-not (Get-Command $c[0] -ErrorAction SilentlyContinue)) { continue }
    $old = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    $rest = @($c | Select-Object -Skip 1)
    $v = (& $c[0] @rest --version 2>&1 | Out-String).Trim()
    $ErrorActionPreference = $old
    if ($v -match '^Python 3\.(\d+)' -and [int]$Matches[1] -ge 10) { return ,$c }
  }
  return $null
}
$pyargs = Find-Python
if (-not $pyargs) {
  Say "  Python 3.10 or newer is not installed."
  if (-not (Ask "  Install Python 3.12 now (winget, for your user only, about 30 MB)?")) { Fail "Python 3 is required." }
  if (-not (Get-Command winget -ErrorAction SilentlyContinue)) {
    Fail "winget is missing. Install 'App Installer' from the Microsoft Store, or install Python yourself."
  }
  Exec @('winget', 'install', '-e', '--id', 'Python.Python.3.12', '--scope', 'user', '--accept-package-agreements', '--accept-source-agreements') | Out-Null
  Refresh-Path
  $pyargs = Find-Python
  if (-not $pyargs) { Fail "Python installed, but Windows has not picked it up yet: close this window and run Setup.cmd again." }
}
Say "  Python: $($pyargs -join ' ')"

if ((Exec ($pyargs + @('-c', 'import pefile, capstone'))) -ne 0) {
  Say "  The Python packages pefile and capstone are missing (about 15 MB)."
  if (-not (Ask "  Install them now (pip, for your user only)?")) { Fail "pefile and capstone are required." }
  Run "Installing pefile and capstone" ($pyargs + @('-m', 'pip', 'install', '--user', 'pefile', 'capstone'))
}

if (-not (Test-Path (Join-Path $T 'lift\lift32.py'))) {
  Say "  The pcrecomp toolkit is not beside this folder ($Toolkit)."
  if (-not (Get-Command git -ErrorAction SilentlyContinue)) { Fail "git is needed to fetch pcrecomp. Install Git for Windows, then run Setup.cmd again." }
  if (-not (Ask "  Download it now (git, about 20 MB)?")) { Fail "pcrecomp is required at $Toolkit." }
  Run "Cloning pcrecomp" @('git', 'clone', '--depth', '1', 'https://github.com/sp00nznet/pcrecomp', $Toolkit)
}
# The toolkit pieces this game needs, each found by a line it adds.
$need = @(@('native32', 'runtime\native32\native32.h', 'native32_input_synthetic'),
          @('the shared presenter', 'runtime\present\present_win.c', 'present_attach'),
          @('Direct3D 6 in a window (gpu3d d3d6, pcrecomp #266)', 'runtime\gpu3d\d3d6.h', 'int windowed;'))
$missing = @($need | Where-Object {
  $f = Join-Path $Toolkit $_[1]
  -not ((Test-Path $f) -and (Select-String -Path $f -Pattern $_[2] -SimpleMatch -Quiet)) } | ForEach-Object { $_[0] })
if ($missing) {
  Fail "your pcrecomp at $Toolkit is missing $($missing -join ', '). Update it to main (git -C `"$Toolkit`" checkout main; git -C `"$Toolkit`" pull), or point PCRECOMP at a checkout that has it."
}
Say "  pcrecomp: $Toolkit"

# Visual Studio 2022 or its Build Tools, with the C++ x86 compiler; CMake and
# Ninja ship inside that workload, so build.cmd needs nothing else.
function Find-VS {
  foreach ($p in @("${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe",
                   "$env:ProgramFiles\Microsoft Visual Studio\Installer\vswhere.exe")) {
    if (Test-Path $p) {
      $vs = & $p -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
      if ($vs) { return $vs }
    }
  }
  return $null
}
if (-not (Find-VS)) {
  Say "  Visual Studio 2022 with the C++ tools is not installed. The recompiled game is C, and this is the compiler."
  if (-not (Ask "  Install the Visual Studio 2022 Build Tools with the C++ workload now (winget, about 3 GB)?")) { Fail "a C compiler (Visual Studio 2022 C++) is required." }
  if (-not (Get-Command winget -ErrorAction SilentlyContinue)) { Fail "winget is missing. Install Visual Studio 2022 Build Tools with 'Desktop development with C++' yourself." }
  Exec @('winget', 'install', '-e', '--id', 'Microsoft.VisualStudio.2022.BuildTools', '--accept-package-agreements', '--accept-source-agreements',
         '--override', '--quiet --wait --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended') | Out-Null
  if (-not (Find-VS)) { Fail "the Build Tools did not install. Install Visual Studio 2022 with 'Desktop development with C++' yourself." }
}
Say "  C compiler: $(Find-VS)"
$env:PCRECOMP = $Toolkit

# ---------------------------------------------------------------- the game
Step 2 "Unpacking your MechWarrior 3 disc into game\"
if ((Test-Path 'game\Mech3.exe') -and -not $Force) {
  Say "  Already in game\ (skipping)."
} else {
  $Disc = $Disc.Trim('"', ' ')
  if (-not $Disc) {
    # A drive with the disc in it, if there is one; otherwise ask.
    $Disc = (Get-PSDrive -PSProvider FileSystem | ForEach-Object { $_.Root } |
             Where-Object { Test-Path (Join-Path $_ 'data1.hdr') } | Select-Object -First 1)
    if ($Disc) { Say "  Found the disc in $Disc" }
  }
  # A folder holding the image (the launcher's pick): the image in it.
  if ($Disc -and (Test-Path $Disc -PathType Container) -and -not (Test-Path (Join-Path $Disc 'data1.hdr')) -and
      -not (Test-Path (Join-Path $Disc 'Mech3.exe'))) {
    $img = Get-ChildItem $Disc -File -ErrorAction SilentlyContinue | Where-Object { $_.Extension -in '.iso', '.mdf' } |
           Sort-Object Extension | Select-Object -First 1
    if ($img) { $Disc = $img.FullName; Say "  The image: $Disc" }
  }
  if (-not $Disc -and $Yes) { Fail "the MechWarrior 3 disc was not found. Insert it, or give its drive, its .iso/.mdf (or a folder holding it) or an installed copy with -GameDir." }
  while (-not ($Disc -and (Test-Path $Disc))) {
    $Disc = (Read-Host "  Paste the drive, disc image (.iso, .mdf) or install folder of MechWarrior 3").Trim('"', ' ')
  }
  Run "Unpacking (about 700 MB)" ($pyargs + @('tools\gamefiles.py', $Disc))
}

# ---------------------------------------------------------------- catalog
Step 3 "Finding every function (about 2 minutes)"
if ((Test-Path 'work\functions.json') -and -not $Force) { Say "  Already done (skipping)." }
else { Run "Disassembling" ($pyargs + @('tools\catalog.py')) }

# ---------------------------------------------------------------- lift
Step 4 "Lifting the game to C (5 to 15 minutes)"
if ((Test-Path 'src\recomp\gen\recomp_dispatch.c') -and -not $Force) { Say "  Already done (skipping)." }
else { Run "Lifting" ($pyargs + @('run_lift.py')) }

# ---------------------------------------------------------------- build
Step 5 "Building build\mw3.exe (10 to 30 minutes)"
# Always: the build only compiles what changed (seconds when nothing did).
$env:CMAKE_ARGS = "-DPCRECOMP=$($Toolkit -replace '\\', '/')"
Run "Compiling" @('cmd', '/c', (Join-Path $Root 'build.cmd'))
Run "Mapping and binding Mech3.exe" @((Join-Path $Root 'build\mw3.exe'))

# ---------------------------------------------------------------- shortcut
Step 6 "Making the shortcut"
$lnk = Join-Path $Root 'MechWarrior 3.lnk'
$sh = New-Object -ComObject WScript.Shell
$s = $sh.CreateShortcut($lnk)
$s.TargetPath = Join-Path $Root 'build\mw3.exe'
$s.Arguments = '--run'
$s.WorkingDirectory = $Root
$s.IconLocation = (Join-Path $Root 'game\Mech3.exe') + ',0'
$s.Save()
Say "  $lnk"

if (-not (Test-Path $lnk)) { Fail "the shortcut was not made." }
Write-Host ""
Say "Done. Double-click 'MechWarrior 3' in this folder to play." 'Green'
Pause-End
exit 0
