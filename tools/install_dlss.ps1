<#
.SYNOPSIS
    Installs NVIDIA DLSS runtime DLLs (nvngx_dlss.dll, nvngx_dlssd.dll, nvngx_dlssg.dll)
    from a user-downloaded NVIDIA DLSS SDK ZIP or folder into Slipstream's dlss folder.
#>
[CmdletBinding()]
param(
    [Parameter(Position = 0)]
    [string]$SourcePath = "",

    [Parameter(Position = 1)]
    [string]$TargetDir = "",

    [switch]$NonInteractive
)

$ErrorActionPreference = "Stop"

if (-not $TargetDir) {
    $baseData = if ($env:SLIPSTREAMVIEWER_USER_DIR) { $env:SLIPSTREAMVIEWER_USER_DIR } else { Join-Path $env:APPDATA "SlipstreamViewer" }
    $TargetDir = Join-Path $baseData "dlss"
}

$DlssNames = @("nvngx_dlss.dll", "nvngx_dlssd.dll", "nvngx_dlssg.dll")
$RoleLabels = @{
    "nvngx_dlss.dll"  = "Super Resolution"
    "nvngx_dlssd.dll" = "Ray Reconstruction"
    "nvngx_dlssg.dll" = "Frame Generation"
    "slipstream_ngx.dll" = "Dog Edition Shim"
}

function Write-Header {
    Write-Host ""
    Write-Host "==============================================================" -ForegroundColor Cyan
    Write-Host "  Slipstream - Dog Edition :: User-Side DLSS DLL Installer"    -ForegroundColor Cyan
    Write-Host "==============================================================" -ForegroundColor Cyan
    Write-Host "Target folder: $TargetDir" -ForegroundColor Gray
    Write-Host ""
}

function Ensure-ViewerClosed {
    while ($true) {
        $procs = @(Get-Process -Name "SlipstreamViewer" -ErrorAction SilentlyContinue)
        if ($procs.Count -eq 0) { return }
        if ($NonInteractive) {
            throw "SlipstreamViewer.exe is currently running and locking DLLs. Close Slipstream first and try again."
        }
        Write-Host "SlipstreamViewer.exe is running (DLLs are locked while open)." -ForegroundColor Yellow
        $ans = Read-Host "Close Slipstream, then press [Enter] to continue (or [Q] to quit)"
        if ($ans -match '^[qQ]') { exit 1 }
    }
}

function Install-FileAtomic([string]$SrcFile, [string]$DestDir, [string]$DestName) {
    New-Item -ItemType Directory -Force -Path $DestDir | Out-Null
    $destPath = Join-Path $DestDir $DestName
    $tmpPath = Join-Path $DestDir (".$DestName." + [Guid]::NewGuid().ToString("N").Substring(0, 8) + ".tmp")
    try {
        Copy-Item -LiteralPath $SrcFile -Destination $tmpPath -Force
        Move-Item -LiteralPath $tmpPath -Destination $destPath -Force
    } catch {
        Remove-Item -LiteralPath $tmpPath -Force -ErrorAction SilentlyContinue
        throw "Failed writing $destPath ($($_.Exception.Message))"
    }
}

function Ensure-CompanionShim {
    $scriptDir = $PSScriptRoot
    $parentDir = Split-Path -Parent $scriptDir
    $candidates = @(
        (Join-Path $parentDir "slipstream_ngx.dll"),
        (Join-Path $scriptDir "slipstream_ngx.dll"),
        (Join-Path $env:LOCALAPPDATA "Programs\Slipstream\slipstream_ngx.dll")
    ) | Where-Object { $_ -and (Test-Path -LiteralPath $_ -PathType Leaf) }

    if ($candidates.Count -eq 0) { return }
    $src = $candidates[0]
    $dst = Join-Path $TargetDir "slipstream_ngx.dll"
    $needCopy = $true
    if (Test-Path -LiteralPath $dst -PathType Leaf) {
        $h1 = (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash
        $h2 = (Get-FileHash -LiteralPath $dst -Algorithm SHA256).Hash
        if ($h1 -eq $h2) { $needCopy = $false }
    }
    if ($needCopy) {
        Install-FileAtomic $src $TargetDir "slipstream_ngx.dll"
        Write-Host "[OK] Installed companion slipstream_ngx.dll into $TargetDir" -ForegroundColor Green
    }
}

function Find-DownloadCandidates {
    $roots = @(
        (Join-Path $env:USERPROFILE "Downloads"),
        (Join-Path $env:USERPROFILE "Desktop")
    ) | Where-Object { Test-Path -LiteralPath $_ -PathType Container }

    $items = @()
    foreach ($r in $roots) {
        $items += Get-ChildItem -LiteralPath $r -Force -ErrorAction SilentlyContinue | Where-Object {
            ($_.PSIsContainer -and $_.Name -match 'DLSS') -or
            (-not $_.PSIsContainer -and $_.Extension -ieq '.zip' -and $_.Name -match 'DLSS|nvngx_dlss')
        }
    }
    return @($items | Sort-Object LastWriteTime -Descending | Select-Object -First 8)
}

function Pick-SourceInteractive {
    while ($true) {
        $cands = Find-DownloadCandidates
        if ($cands.Count -gt 0) {
            Write-Host "Detected potential NVIDIA DLSS downloads:" -ForegroundColor Green
            for ($i = 0; $i -lt $cands.Count; $i++) {
                $kind = if ($cands[$i].PSIsContainer) { "DIR" } else { "ZIP" }
                Write-Host ("  [{0}] ({1}) {2}" -f ($i + 1), $kind, $cands[$i].FullName)
            }
            Write-Host ""
            Write-Host "  [B] Browse for a ZIP archive or folder manually"
            Write-Host "  [O] Open https://github.com/NVIDIA/DLSS/releases in your browser"
            Write-Host "  [Q] Quit"
            $choice = (Read-Host "Pick an option [default = 1]").Trim()
            if ($choice -eq "") { $choice = "1" }
        } else {
            Write-Host "No DLSS download found yet in Downloads or Desktop." -ForegroundColor Yellow
            Write-Host ""
            Write-Host "How to get NVIDIA's official DLLs (~10 seconds):" -ForegroundColor White
            Write-Host "  1. Open https://github.com/NVIDIA/DLSS/releases (press [O] below)."
            Write-Host "  2. Under the latest release, click 'Source code (zip)' (under Assets)."
            Write-Host "  3. Come back here and press [Enter] - or drag the zip onto Install-DLSS.bat."
            Write-Host ""
            Write-Host "  [O] Open NVIDIA DLSS Releases page in browser"
            Write-Host "  [B] Browse for a ZIP archive or folder manually"
            Write-Host "  [Enter] Re-scan Downloads folder"
            Write-Host "  [Q] Quit"
            $choice = (Read-Host "Choose an option [default = O]").Trim()
            if ($choice -eq "") { $choice = "O" }
        }

        if ($choice -match '^[qQ]') { exit 0 }
        if ($choice -match '^[oO]') {
            Start-Process "https://github.com/NVIDIA/DLSS/releases"
            Write-Host "`nBrowser opened. Download 'Source code (zip)' from the latest release, then press [Enter] here..." -ForegroundColor Cyan
            $null = Read-Host
            continue
        }
        if ($choice -match '^[bB]') {
            Add-Type -AssemblyName System.Windows.Forms | Out-Null
            $mode = Read-Host "Browse for [Z]IP file or [F]older? [Z/F, default Z]"
            if ($mode -match '^[fF]') {
                $dlg = New-Object System.Windows.Forms.FolderBrowserDialog
                $dlg.Description = "Select the extracted NVIDIA DLSS SDK folder (or folder containing nvngx_dlss*.dll)"
                if ($dlg.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) { return $dlg.SelectedPath }
            } else {
                $dlg = New-Object System.Windows.Forms.OpenFileDialog
                $dlg.Filter = "ZIP archives (*.zip)|*.zip|DLSS DLLs (nvngx_dlss*.dll)|nvngx_dlss*.dll|All files (*.*)|*.*"
                $dlg.Title = "Select NVIDIA DLSS SDK ZIP or DLL"
                if ($dlg.ShowDialog() -eq [System.Windows.Forms.DialogResult]::OK) { return $dlg.FileName }
            }
            continue
        }
        $num = 0
        if ([int]::TryParse($choice, [ref]$num) -and $num -ge 1 -and $num -le $cands.Count) {
            return $cands[$num - 1].FullName
        }
        Write-Host "Invalid selection '$choice'." -ForegroundColor Red
    }
}

function Score-CandidatePath([string]$p) {
    $norm = $p.Replace('/', '\').ToLowerInvariant()
    if ($norm -match '\\dev\\' -or $norm -match '_dev') { return -100 }
    $score = 0
    if ($norm -match '\\rel\\') { $score += 100 }
    if ($norm -match 'windows_x86_64') { $score += 50 }
    if ($norm -match 'x64') { $score += 10 }
    return $score
}

function Install-FromZip([string]$ZipPath) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem | Out-Null
    $zip = [System.IO.Compression.ZipFile]::OpenRead($ZipPath)
    $tmpExtract = Join-Path ([IO.Path]::GetTempPath()) ("slipstream-dlss-" + [Guid]::NewGuid().ToString("N").Substring(0, 8))
    New-Item -ItemType Directory -Force -Path $tmpExtract | Out-Null
    $installed = 0
    try {
        foreach ($dllName in $DlssNames) {
            $matches = @($zip.Entries | Where-Object {
                ($_.Name -ieq $dllName) -and ($_.Length -gt 0)
            })
            if ($matches.Count -eq 0) { continue }

            $best = $matches | Sort-Object { Score-CandidatePath $_.FullName } -Descending | Select-Object -First 1
            if ((Score-CandidatePath $best.FullName) -lt 0) {
                Write-Warning "Skipping dev-only $dllName ($($best.FullName)) because only watermarked dev builds were found."
                continue
            }
            $tmpOut = Join-Path $tmpExtract $dllName
            [System.IO.Compression.ZipFileExtensions]::ExtractToFile($best, $tmpOut, $true)
            Install-FileAtomic $tmpOut $TargetDir $dllName
            Write-Host ("  [+] {0,-18} <- {1}" -f $dllName, $best.FullName) -ForegroundColor Green
            $installed++
        }
    } finally {
        $zip.Dispose()
        Remove-Item -LiteralPath $tmpExtract -Recurse -Force -ErrorAction SilentlyContinue
    }
    return $installed
}

function Install-FromDirectory([string]$DirPath) {
    $installed = 0
    $relPref = Join-Path $DirPath "lib\Windows_x86_64\rel"
    foreach ($dllName in $DlssNames) {
        $chosen = $null
        $direct = Join-Path $relPref $dllName
        if (Test-Path -LiteralPath $direct -PathType Leaf) {
            $chosen = $direct
        } else {
            $found = @(Get-ChildItem -LiteralPath $DirPath -Filter $dllName -Recurse -File -ErrorAction SilentlyContinue |
                Sort-Object { Score-CandidatePath $_.FullName } -Descending)
            if ($found.Count -gt 0 -and (Score-CandidatePath $found[0].FullName) -ge 0) {
                $chosen = $found[0].FullName
            }
        }
        if ($chosen) {
            Install-FileAtomic $chosen $TargetDir $dllName
            Write-Host ("  [+] {0,-18} <- {1}" -f $dllName, $chosen) -ForegroundColor Green
            $installed++
        }
    }
    return $installed
}

function Show-Summary {
    Write-Host ""
    Write-Host "Installed DLLs in ${TargetDir}:" -ForegroundColor Cyan
    foreach ($name in @("slipstream_ngx.dll", "nvngx_dlss.dll", "nvngx_dlssd.dll", "nvngx_dlssg.dll")) {
        $p = Join-Path $TargetDir $name
        $role = $RoleLabels[$name]
        if (Test-Path -LiteralPath $p -PathType Leaf) {
            $fi = Get-Item -LiteralPath $p
            $ver = $fi.VersionInfo.ProductVersion
            if (-not $ver) { $ver = $fi.VersionInfo.FileVersion }
            if (-not $ver -and $name -eq "slipstream_ngx.dll") { $ver = "1.4.1 (ABI v1)" }
            if (-not $ver) { $ver = "local" }
            $mb = "{0:N2} MB" -f ($fi.Length / 1MB)
            Write-Host ("  [OK] {0,-18} ({1,-18}) {2,-15} {3}" -f $name, $role, ("v" + $ver), $mb) -ForegroundColor Green
        } else {
            Write-Host ("  [--] {0,-18} ({1,-18}) NOT INSTALLED" -f $name, $role) -ForegroundColor DarkYellow
        }
    }

    try {
        $hags = (Get-ItemProperty -Path "HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers" -Name "HwSchMode" -ErrorAction Stop).HwSchMode
        if ($hags -ne 2) {
            Write-Host "`nNote: Windows Hardware-Accelerated GPU Scheduling (HwSchMode=$hags) looks off." -ForegroundColor Yellow
            Write-Host "      DLSS Frame Generation requires Settings -> System -> Display -> Graphics -> Hardware-accelerated GPU scheduling." -ForegroundColor Yellow
        }
    } catch { }
    Write-Host "`nDone! Restart Slipstream and pick a DLSS mode under Preferences -> Graphics -> Advanced." -ForegroundColor Cyan
}

# ---- Main ----
Write-Header
Ensure-ViewerClosed
New-Item -ItemType Directory -Force -Path $TargetDir | Out-Null
Ensure-CompanionShim

if (-not $SourcePath) {
    if ($NonInteractive) {
        throw "SourcePath is required in -NonInteractive mode."
    }
    $SourcePath = Pick-SourceInteractive
}

if (-not (Test-Path -LiteralPath $SourcePath)) {
    throw "Source path not found: $SourcePath"
}

$resolved = (Resolve-Path -LiteralPath $SourcePath).Path
Write-Host "Installing release (rel) DLSS DLLs from: $resolved`n" -ForegroundColor White

$count = 0
if (Test-Path -LiteralPath $resolved -PathType Container) {
    $count = Install-FromDirectory $resolved
} elseif ($resolved -match '\.zip$') {
    $count = Install-FromZip $resolved
} elseif ((Split-Path -Leaf $resolved) -in $DlssNames) {
    $leaf = Split-Path -Leaf $resolved
    Install-FileAtomic $resolved $TargetDir $leaf
    Write-Host ("  [+] {0,-18} <- {1}" -f $leaf, $resolved) -ForegroundColor Green
    $count = 1
} else {
    throw "Expected a .zip archive, an extracted DLSS folder, or nvngx_dlss*.dll (got: $resolved)"
}

if ($count -eq 0) {
    throw "No release (rel) nvngx_dlss*.dll files were found inside: $resolved"
}

Show-Summary
exit 0
