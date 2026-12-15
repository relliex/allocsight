# SPDX-License-Identifier: MIT
# Automated build, package, git tag, and GitHub Release script for AllocSight

param(
    [Parameter(Mandatory = $true)]
    [ValidatePattern('^\d+\.\d+\.\d+$')]
    [string]$Version,

    [string]$Title = "",
    [string]$NotesFile = "",
    [string]$Repo = "relliex/allocsight",
    [switch]$SkipBuild,
    [switch]$AllowDirty,
    [switch]$DryRun
)

$ErrorActionPreference = "Stop"

function Resolve-GhExe {
    $cmd = Get-Command "gh" -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $candidates = @(
        "C:\Program Files\GitHub CLI\gh.exe",
        "C:\Program Files (x86)\GitHub CLI\gh.exe",
        (Join-Path $env:LOCALAPPDATA "Programs\GitHub CLI\gh.exe")
    )
    foreach ($p in $candidates) {
        if ($p -and (Test-Path $p)) { return $p }
    }
    throw "GitHub CLI (gh.exe) not found. Install via: winget install GitHub.cli && gh auth login"
}

$RepoRoot = Split-Path -Parent (Split-Path -Parent $MyInvocation.MyCommand.Path)
$Tag      = "v$Version"
$ExePath  = Join-Path $RepoRoot "allocsight.exe"
$ZipPath  = Join-Path $RepoRoot "allocsight-$Tag-windows-x64.zip"
$GhExe    = Resolve-GhExe

Write-Host "[Release] RepoRoot : $RepoRoot" -ForegroundColor Cyan
Write-Host "[Release] Tag      : $Tag ($Repo)" -ForegroundColor Cyan
Write-Host "[Release] gh CLI   : $GhExe" -ForegroundColor Cyan

# 1. Verify gh CLI authentication
& $GhExe auth status | Out-Null
if ($LASTEXITCODE -ne 0) {
    throw "gh CLI is not authenticated. Run: `"$GhExe`" auth login"
}

# 2. Check clean git working tree unless AllowDirty or DryRun
Push-Location $RepoRoot
try {
    $dirty = git status --porcelain
    if (-not $AllowDirty -and -not $DryRun -and $dirty) {
        throw "Working tree has uncommitted changes. Commit or stash first (or pass -AllowDirty)."
    }

    # 3. Build release binary
    if (-not $SkipBuild) {
        & (Join-Path $RepoRoot "build.ps1")
    }
    if (-not (Test-Path $ExePath)) {
        throw "Compiled binary missing at $ExePath"
    }

    $verOut = (& $ExePath --version).Trim()
    if ($verOut -notmatch [regex]::Escape($Tag)) {
        throw "Binary version mismatch: expected '$Tag' in '$verOut'"
    }
    Write-Host "[Release] Verified binary: $verOut" -ForegroundColor Green

    # 4. Package windows-x64 archive (zero-dependency single exe)
    if (Test-Path $ZipPath) { Remove-Item $ZipPath -Force }
    Compress-Archive -Path $ExePath -DestinationPath $ZipPath -CompressionLevel Optimal

    $exeInfo = Get-Item $ExePath
    $zipInfo = Get-Item $ZipPath
    $exeHash = (Get-FileHash $ExePath -Algorithm SHA256).Hash
    $zipHash = (Get-FileHash $ZipPath -Algorithm SHA256).Hash

    Write-Host ""
    Write-Host "| File | Size | SHA-256 Checksum |" -ForegroundColor Yellow
    Write-Host "| :--- | :--- | :--- |"
    Write-Host "| ``allocsight.exe`` | $($exeInfo.Length.ToString('N0')) bytes | ``$exeHash`` |"
    Write-Host "| ``$(Split-Path -Leaf $ZipPath)`` | $($zipInfo.Length.ToString('N0')) bytes | ``$zipHash`` |"
    Write-Host ""

    if (-not $Title) {
        $Title = "AllocSight $Tag"
    }

    $notesArgs = @()
    if ($NotesFile) {
        if (-not (Test-Path $NotesFile)) {
            throw "NotesFile not found: $NotesFile"
        }
        $notesArgs = @("--notes-file", (Resolve-Path $NotesFile).Path)
    } else {
        $notesArgs = @("--generate-notes")
    }

    if ($DryRun) {
        Write-Host "[DryRun] Skipping git push and gh release create." -ForegroundColor Yellow
        Write-Host "[DryRun] Would run: git tag -a $Tag -m `"AllocSight $Tag`" (if absent)"
        Write-Host "[DryRun] Would run: git push origin main && git push origin $Tag"
        Write-Host "[DryRun] Would run: `"$GhExe`" release create $Tag `"$ExePath`" `"$ZipPath`" --repo $Repo --title `"$Title`" $($notesArgs -join ' ') --latest"
        return
    }

    # 5. Create annotated tag if absent, push main & tag
    $existingTag = git tag -l $Tag
    if (-not $existingTag) {
        git tag -a $Tag -m "AllocSight $Tag"
        if ($LASTEXITCODE -ne 0) { throw "git tag failed" }
    }
    git push origin main
    if ($LASTEXITCODE -ne 0) { throw "git push origin main failed" }
    git push origin $Tag
    if ($LASTEXITCODE -ne 0) { throw "git push origin $Tag failed" }

    # 6. Publish GitHub Release with binary & zip archive
    & $GhExe release create $Tag $ExePath $ZipPath --repo $Repo --title $Title @notesArgs --latest
    if ($LASTEXITCODE -ne 0) { throw "gh release create failed" }

    Write-Host "[Release] Successfully published https://github.com/$Repo/releases/tag/$Tag" -ForegroundColor Green
} finally {
    Pop-Location
}
