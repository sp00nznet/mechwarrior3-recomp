# tools/vmrun.ps1: one muted run on a netlab test VM, started over SSH. The
# game is at -Game, the host at <Out>\mw3.exe. The host's own arguments are
# read from <Out>\<Name>.args (one line: quoting through ssh mangles them).
# Output goes to <Out>\<Name>.log (and the --shot files it names); the run is
# stopped after -Secs whatever happens.
# By default it runs on the VM's logged-on desktop through a scheduled task:
# a process started over SSH is in session 0, where Direct3D finds no adapter.
# -Headless runs it in the ssh session instead.
#   powershell -File vmrun.ps1 -Name boot -Secs 90 [-Headless]
param([string]$Name = 'run', [int]$Secs = 90, [switch]$Headless,
      [string]$Game = 'C:\netlab\mw3game', [string]$Out = 'C:\netlab\mw3-run')
$env:PCRECOMP_MUTE = '1'
$Exe = Join-Path $Out 'mw3.exe'
$log = Join-Path $Out "$Name.log"
$extra = ''
$argFile = Join-Path $Out "$Name.args"
if (Test-Path $argFile) { $extra = (Get-Content $argFile -Raw).Trim() }
if (-not $Headless) {
    $cmd = Join-Path $Out 'run-desktop.cmd'
    Set-Content $cmd -Encoding ascii ("@set PCRECOMP_MUTE=1`r`n@cd /d `"$Out`"`r`n" +
        "@`"$Exe`" --run --game `"$Game`" $extra > `"$log`" 2> `"$log.err`"`r`n")
    schtasks /Create /TN netlab-mw3 /TR $cmd /SC ONCE /ST 23:59 /IT /F | Out-Null
    schtasks /Run /TN netlab-mw3 | Out-Null
    $t0 = Get-Date
    Start-Sleep 5
    while (((Get-Date) - $t0).TotalSeconds -lt $Secs -and (Get-Process mw3 -ErrorAction SilentlyContinue)) { Start-Sleep 2 }
    Get-Process mw3 -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
    schtasks /End /TN netlab-mw3 2>$null | Out-Null
    schtasks /Change /TN netlab-mw3 /DISABLE 2>$null | Out-Null   # else its 23:59 trigger starts the game again
    Start-Sleep 1
    Add-Content $log ("[vmrun] desktop run ended after {0:n0} s" -f ((Get-Date) - $t0).TotalSeconds)
    exit 0
}
$a = "--run --game `"$Game`" $extra"
$p = Start-Process -FilePath $Exe -ArgumentList $a -WorkingDirectory $Out -PassThru -NoNewWindow `
     -RedirectStandardOutput $log -RedirectStandardError "$log.err"
$null = $p.Handle   # else ExitCode reads empty after the wait
$t0 = Get-Date
if (-not $p.WaitForExit($Secs * 1000)) { Add-Content $log "[vmrun] still running after $Secs s: stopped" }
Get-Process mw3 -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Add-Content $log ("[vmrun] exit {0} after {1:n0} s" -f $p.ExitCode, ((Get-Date) - $t0).TotalSeconds)
