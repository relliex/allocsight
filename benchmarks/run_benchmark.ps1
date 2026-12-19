<#
.SYNOPSIS
    Reproducible Open-Source & Industry Peer Disk Scanning Benchmark for AllocSight.
.DESCRIPTION
    Generates a deterministic 100,000-file (1,101-directory, 512 B/file) NTFS test corpus
    (48.8 MB logical size / 390.6 MB physical 4 KB cluster allocation) and runs a fair,
    same-volume warm-cache benchmark using native >NUL redirection across AllocSight,
    open-source peer CLI scanners (dua, fd, gdu, erdtree, diskus, pdu, dust), Microsoft
    Sysinternals du64, and built-in/scripting baselines (Robocopy, .NET, Python, Node.js, PowerShell).
.PARAMETER CorpusDir
    Directory where the 100,000-file corpus will be created (defaults to a temp folder on the same volume as the repo).
.PARAMETER ToolsDir
    Optional directory containing portable peer binaries (dua.exe, fd.exe, gdu*.exe, erd*.exe, diskus.exe, pdu*.exe, dust.exe, du64.exe).
    Any peer tool also found in PATH is automatically included.
.PARAMETER Runs
    Number of warm-cache runs per fast tool (median reported; default: 5).
.PARAMETER KeepCorpus
    Preserve the generated corpus after finishing.
#>
param(
    [string]$CorpusDir = "",
    [string]$ToolsDir  = "",
    [int]$Runs = 5,
    [switch]$KeepCorpus
)

$ErrorActionPreference = "Stop"
$RepoRoot = Split-Path -Parent $PSScriptRoot
$AllocExe = Join-Path $RepoRoot "allocsight.exe"

if (-not (Test-Path $AllocExe)) {
    Write-Error "allocsight.exe not found at $AllocExe. Run .\build.ps1 first."
}

if (-not $CorpusDir) {
    $CorpusDir = Join-Path $env:TEMP ("allocsight_peer_bench_" + (Get-Random))
}

function Find-PeerExe([string]$Pattern, [string]$CmdName) {
    if ($ToolsDir -and (Test-Path $ToolsDir)) {
        $found = Get-ChildItem -Path $ToolsDir -Recurse -Filter $Pattern -File -ErrorAction SilentlyContinue | Select-Object -First 1
        if ($found) { return $found.FullName }
    }
    $cmd = Get-Command $CmdName -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    return $null
}

Write-Host "[1/3] Preparing deterministic 100,000-file NTFS corpus at $CorpusDir ..." -ForegroundColor Cyan
$needCreate = $true
if (Test-Path $CorpusDir) {
    $existing = [System.IO.Directory]::GetFiles($CorpusDir, "*", [System.IO.SearchOption]::AllDirectories).Length
    if ($existing -eq 100000) { $needCreate = $false }
}

if ($needCreate) {
    if (Test-Path $CorpusDir) { Remove-Item -LiteralPath $CorpusDir -Recurse -Force }
    [System.IO.Directory]::CreateDirectory($CorpusDir) | Out-Null
    $csharp = @"
using System;
using System.IO;
using System.Threading.Tasks;
public static class AllocSightBenchCorpus {
    public static void Generate(string root) {
        byte[] payload = new byte[512];
        for (int i = 0; i < payload.Length; i++) payload[i] = (byte)(65 + (i % 26));
        Parallel.For(0, 100, d1 => {
            string p1 = Path.Combine(root, "dir_" + d1.ToString("D3"));
            Directory.CreateDirectory(p1);
            for (int d2 = 0; d2 < 10; d2++) {
                string p2 = Path.Combine(p1, "sub_" + d2.ToString("D2"));
                Directory.CreateDirectory(p2);
                for (int f = 0; f < 100; f++) {
                    File.WriteAllBytes(Path.Combine(p2, "file_" + f.ToString("D3") + ".dat"), payload);
                }
            }
        });
    }
}
"@
    if (-not ("AllocSightBenchCorpus" -as [type])) { Add-Type -TypeDefinition $csharp }
    [AllocSightBenchCorpus]::Generate($CorpusDir)
}

$errTmp    = Join-Path $env:TEMP "allocsight_bench_err.tmp"
$pyScandir = Join-Path $env:TEMP "allocsight_bench_scandir.py"
$nodeStat  = Join-Path $env:TEMP "allocsight_bench_node.js"

Set-Content -Path $pyScandir -Encoding UTF8 -Value @"
import os, sys
def walk(p):
    c = 0; s = 0
    with os.scandir(p) as it:
        for e in it:
            if e.is_dir(follow_symlinks=False):
                cc, ss = walk(e.path); c += cc; s += ss
            else:
                c += 1; s += e.stat(follow_symlinks=False).st_size
    return c, s
print(walk(sys.argv[1]))
"@

Set-Content -Path $nodeStat -Encoding UTF8 -Value @"
const fs = require('fs'), path = require('path');
let c = 0, s = 0;
function walk(d) {
    for (const e of fs.readdirSync(d, { withFileTypes: true })) {
        const p = path.join(d, e.name);
        if (e.isDirectory()) walk(p);
        else { c++; s += fs.statSync(p).size; }
    }
}
walk(process.argv[2]);
console.log(c, s);
"@

function Measure-Proc([string]$Name, [string]$Exe, [string]$ArgsStr, [int]$Iterations) {
    Write-Host "  -> Benchmarking $Name ..."
    Start-Process -FilePath $Exe -ArgumentList $ArgsStr -NoNewWindow -Wait -RedirectStandardOutput "NUL" -RedirectStandardError $errTmp
    $times = @()
    for ($r = 0; $r -lt $Iterations; $r++) {
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        Start-Process -FilePath $Exe -ArgumentList $ArgsStr -NoNewWindow -Wait -RedirectStandardOutput "NUL" -RedirectStandardError $errTmp
        $sw.Stop()
        $times += $sw.Elapsed.TotalMilliseconds
    }
    $sorted = $times | Sort-Object
    $med = [Math]::Round($sorted[[int][Math]::Floor($Iterations / 2)], 1)
    $fps = [int][Math]::Round(100000.0 / ($med / 1000.0))
    [PSCustomObject]@{ Tool = $Name; Median_ms = $med; FilesPerSec = $fps }
}

function Measure-Inline([string]$Name, [int]$Iterations, [scriptblock]$Action) {
    Write-Host "  -> Benchmarking $Name ..."
    & $Action | Out-Null
    $times = @()
    for ($r = 0; $r -lt $Iterations; $r++) {
        $sw = [System.Diagnostics.Stopwatch]::StartNew()
        & $Action | Out-Null
        $sw.Stop()
        $times += $sw.Elapsed.TotalMilliseconds
    }
    $sorted = $times | Sort-Object
    $med = [Math]::Round($sorted[[int][Math]::Floor($Iterations / 2)], 1)
    $fps = [int][Math]::Round(100000.0 / ($med / 1000.0))
    [PSCustomObject]@{ Tool = $Name; Median_ms = $med; FilesPerSec = $fps }
}

try {
    # Warm FS cache once
    & $AllocExe tree $CorpusDir -d 1 -q | Out-Null

    Write-Host "[2/3] Running Warm-Cache Benchmarks (native >NUL redirect, $Runs runs median) ..." -ForegroundColor Cyan
    $results = @()
    $results += Measure-Proc "AllocSight v1.2.0 (-t 16)" $AllocExe "tree `"$CorpusDir`" -d 2 -n 20 -t 16 -q" $Runs
    $results += Measure-Proc "AllocSight v1.2.0 (-t 4)"  $AllocExe "tree `"$CorpusDir`" -d 2 -n 20 -t 4 -q"  $Runs
    $results += Measure-Proc "AllocSight v1.2.0 (-t 1)"  $AllocExe "tree `"$CorpusDir`" -d 2 -n 20 -t 1 -q"  $Runs

    $duaExe    = Find-PeerExe "dua.exe"    "dua"
    $fdExe     = Find-PeerExe "fd.exe"     "fd"
    $gduExe    = Find-PeerExe "gdu*.exe"   "gdu"
    $erdExe    = Find-PeerExe "erd*.exe"   "erd"
    $diskusExe = Find-PeerExe "diskus.exe" "diskus"
    $pduExe    = Find-PeerExe "pdu*.exe"   "pdu"
    $dustExe   = Find-PeerExe "dust.exe"   "dust"
    $du64Exe   = Find-PeerExe "du64.exe"   "du64"

    if ($duaExe)    { $results += Measure-Proc "dua (Rust)"                $duaExe    "aggregate `"$CorpusDir`"" $Runs }
    if ($fdExe)     { $results += Measure-Proc "fd (Rust, traversal ref)"  $fdExe     "--unrestricted . `"$CorpusDir`"" $Runs }
    if ($gduExe)    { $results += Measure-Proc "gdu (Go)"                  $gduExe    "-n -p -c `"$CorpusDir`"" $Runs }
    if ($erdExe)    { $results += Measure-Proc "erdtree (Rust, logical)"   $erdExe    "-L 2 -i -H --disk-usage logical `"$CorpusDir`"" $Runs }
    if ($diskusExe) { $results += Measure-Proc "diskus (Rust)"             $diskusExe "`"$CorpusDir`"" ([Math]::Min($Runs, 3)) }
    if ($pduExe)    { $results += Measure-Proc "pdu (Rust)"                $pduExe    "-d 2 `"$CorpusDir`"" ([Math]::Min($Runs, 3)) }
    if ($dustExe)   { $results += Measure-Proc "dust (Rust)"               $dustExe   "-d 2 -n 20 -P -r `"$CorpusDir`"" ([Math]::Min($Runs, 3)) }
    if ($du64Exe)   { $results += Measure-Proc "Sysinternals du64"         $du64Exe   "-accepteula -q -nobanner `"$CorpusDir`"" 2 }

    $results += Measure-Proc   "Robocopy (/MT:16 /NFL /NDL)" "robocopy.exe" "`"$CorpusDir`" NULL /L /S /NJH /BYTES /NFL /NDL /XJ /R:0 /W:0 /MT:16" $Runs
    $results += Measure-Inline "PowerShell (.NET EnumerateFiles)" $Runs {
        $sum = 0L
        foreach ($f in [System.IO.DirectoryInfo]::new($CorpusDir).EnumerateFiles('*', [System.IO.SearchOption]::AllDirectories)) { $sum += $f.Length }
    }
    if (Get-Command python -ErrorAction SilentlyContinue) {
        $results += Measure-Proc "Python (os.scandir)" "python.exe" "`"$pyScandir`" `"$CorpusDir`"" $Runs
    }
    if (Get-Command node -ErrorAction SilentlyContinue) {
        $results += Measure-Proc "Node.js (fs.readdir+stat)" "node.exe" "`"$nodeStat`" `"$CorpusDir`"" ([Math]::Min($Runs, 2))
    }
    $results += Measure-Proc "PowerShell (Get-ChildItem)" "pwsh.exe" "-NoProfile -Command `"(Get-ChildItem -LiteralPath '$CorpusDir' -Recurse -File -Force | Measure-Object Length -Sum).Sum`"" ([Math]::Min($Runs, 3))

    Write-Host "`n[3/3] Sorted Benchmark Summary (Fastest to Slowest):" -ForegroundColor Green
    $results | Sort-Object Median_ms | Format-Table -AutoSize
} finally {
    Remove-Item -LiteralPath $pyScandir, $nodeStat, $errTmp -Force -ErrorAction SilentlyContinue
    if (-not $KeepCorpus) {
        Remove-Item -LiteralPath $CorpusDir -Recurse -Force -ErrorAction SilentlyContinue
    }
}
