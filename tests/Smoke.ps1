#requires -Version 5.1
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$release = Join-Path $root 'dist\FolderFollow.exe'
$timeoutMs = 5000

function Test-FolderFollowBusy {
    $instances = [Diagnostics.Process]::GetProcessesByName('FolderFollow')
    try { return $instances.Length -gt 0 }
    finally { foreach ($instance in $instances) { $instance.Dispose() } }
}

function Start-FolderFollowTestProcess([string]$Exe, [switch]$ExitRequest) {
    $info = [Diagnostics.ProcessStartInfo]::new()
    $info.FileName = $Exe
    $info.WorkingDirectory = Split-Path -Parent $Exe
    $info.UseShellExecute = $false
    $info.WindowStyle = [Diagnostics.ProcessWindowStyle]::Hidden
    if ($ExitRequest) { $info.Arguments = '/exit' }
    return [Diagnostics.Process]::Start($info)
}

function Invoke-FolderFollowSmoke([string]$Exe, [string]$CaseName) {
    if (Test-FolderFollowBusy) {
        Write-Warning "SKIP $CaseName - FolderFollow is already running."
        return
    }
    $app = $duplicate = $shutdown = $null
    try {
        # Measure first GUI input idle, including process creation. No disk cache flush.
        $clock = [Diagnostics.Stopwatch]::StartNew()
        $app = Start-FolderFollowTestProcess $Exe
        if (!$app.WaitForInputIdle($timeoutMs) -or $app.HasExited) {
            throw "$CaseName failed to reach GUI input idle."
        }
        $startupMs = $clock.Elapsed.TotalMilliseconds
        Start-Sleep -Milliseconds 250
        $app.Refresh()
        $cpuBefore = $app.TotalProcessorTime.TotalMilliseconds
        $clock.Restart()
        Start-Sleep -Milliseconds 2000
        $app.Refresh()
        $cpuMs = $app.TotalProcessorTime.TotalMilliseconds - $cpuBefore
        $idleMs = $clock.Elapsed.TotalMilliseconds
        $privateBytes = $app.PrivateMemorySize64
        $workingBytes = $app.WorkingSet64
        $peakBytes = $app.PeakWorkingSet64

        $duplicate = Start-FolderFollowTestProcess $Exe
        if (!$duplicate.WaitForExit($timeoutMs) -or $duplicate.ExitCode -ne 0 -or $app.HasExited) {
            throw "$CaseName failed single-instance check."
        }
        # Only request shutdown while this test still owns the original process.
        if ($app.MainModule.FileName -ne $Exe -or $app.HasExited) {
            throw "$CaseName instance changed before shutdown."
        }
        $shutdown = Start-FolderFollowTestProcess $Exe -ExitRequest
        if (!$shutdown.WaitForExit($timeoutMs) -or $shutdown.ExitCode -ne 0 -or
            !$app.WaitForExit($timeoutMs) -or $app.ExitCode -ne 0) {
            throw "$CaseName failed graceful /exit check."
        }
        [pscustomobject]@{
            Case = $CaseName
            Bytes = (Get-Item -LiteralPath $Exe).Length
            StartToInputIdleMs = [math]::Round($startupMs, 2)
            IdleElapsedMs = [math]::Round($idleMs, 2)
            IdleCpuMs = [math]::Round($cpuMs, 3)
            IdlePrivateMiB = [math]::Round($privateBytes / 1MB, 2)
            IdleWorkingSetMiB = [math]::Round($workingBytes / 1MB, 2)
            PeakWorkingSetMiB = [math]::Round($peakBytes / 1MB, 2)
            SingleInstance = 'PASS'
            GracefulExit = 'PASS'
        }
    }
    finally {
        # On failures, only clean up processes created by this invocation.
        foreach ($process in @($shutdown, $duplicate, $app)) {
            if ($null -eq $process) { continue }
            try {
                if (!$process.HasExited) {
                    $process.Kill()
                    [void]$process.WaitForExit($timeoutMs)
                }
            }
            finally { $process.Dispose() }
        }
    }
}

if (Test-FolderFollowBusy) {
    Write-Warning 'SKIP - FolderFollow is already running.'
    return
}
if (!(Test-Path -LiteralPath $release -PathType Leaf)) { throw "Missing $release" }
Invoke-FolderFollowSmoke $release 'dist'

# Windows PowerShell 5.1 may read a BOM-less UTF-8 script using the system code page.
$portableName = -join [char[]](0x4fbf, 0x643a, 0x20, 0x6d4b, 0x8bd5)
$portableDir = Join-Path (Join-Path $root 'build') $portableName
$portable = Join-Path $portableDir 'FolderFollow.exe'
if (Test-Path -LiteralPath $portableDir) { throw "Test directory already exists: $portableDir" }
[void](New-Item -Path $portableDir -ItemType Directory)
try {
    [IO.File]::Copy($release, $portable, $false)
    try { Invoke-FolderFollowSmoke $portable 'portable' }
    finally { Remove-Item -LiteralPath $portable }
}
finally { [IO.Directory]::Delete($portableDir, $false) }
