param(
    [switch]$CheckOnly,
    [string]$InstallDir = ''
)

$ErrorActionPreference = 'Stop'
$Repo = 'TheOmnom/Slipstream-Dog-Edition'
$ReleasesApi = "https://api.github.com/repos/$Repo/releases?per_page=10"

if (-not $InstallDir) {
    $parentExe = Join-Path (Split-Path -Parent $PSScriptRoot) 'SlipstreamViewer.exe'
    if (Test-Path -LiteralPath $parentExe) {
        $InstallDir = Split-Path -Parent $PSScriptRoot
    } else {
        $InstallDir = Join-Path $env:LOCALAPPDATA 'Programs\Slipstream'
    }
}

function Parse-DogTuple([string]$TagOrVer) {
    $verPart = $TagOrVer
    $dogRev = 0
    if ($TagOrVer -match '^(.*?)-dog\.(\d+)') {
        $verPart = $Matches[1]
        $dogRev = [int]$Matches[2]
    }
    $nums = @([regex]::Matches($verPart, '\d+') | ForEach-Object { [int]$_.Value })
    while ($nums.Count -lt 4) { $nums += 0 }
    return @($nums[0], $nums[1], $nums[2], $nums[3], $dogRev)
}

function Compare-Tuples($A, $B) {
    for ($i = 0; $i -lt 5; $i++) {
        if ($A[$i] -gt $B[$i]) { return 1 }
        if ($A[$i] -lt $B[$i]) { return -1 }
    }
    return 0
}

$installedLabel = '0.0.0.0'
$dogJson = Join-Path $InstallDir 'dog_edition.json'
$bdJson = Join-Path $InstallDir 'build_data.json'
if (Test-Path -LiteralPath $dogJson) {
    $dj = Get-Content -LiteralPath $dogJson -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($dj.tag) { $installedLabel = [string]$dj.tag }
    elseif ($dj.version) { $installedLabel = "$($dj.version)-dog.1" }
} elseif (Test-Path -LiteralPath $bdJson) {
    $bj = Get-Content -LiteralPath $bdJson -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($bj.Version) { $installedLabel = "$($bj.Version)-dog.1" }
}

$curTuple = Parse-DogTuple $installedLabel
Write-Host "Installed Dog Edition build : $installedLabel ($InstallDir)"

$headers = @{
    'Accept'     = 'application/vnd.github+json'
    'User-Agent' = 'Slipstream-Dog-Edition-Updater'
}
$releases = Invoke-RestMethod -Uri $ReleasesApi -Headers $headers -TimeoutSec 20
$latest = $null
foreach ($rel in $releases) {
    if ($rel.draft -or $rel.prerelease) { continue }
    $setup = $rel.assets | Where-Object { $_.name -like '*_Setup.exe' } | Select-Object -First 1
    if ($setup) {
        $latest = $rel
        break
    }
}

if (-not $latest) {
    Write-Host 'Could not find a published Dog Edition installer on GitHub Releases.' -ForegroundColor Yellow
    exit 1
}

$latestTag = [string]$latest.tag_name
$latestTuple = Parse-DogTuple $latestTag
Write-Host "Latest GitHub Release      : $latestTag"

$cmp = Compare-Tuples $latestTuple $curTuple
if ($CheckOnly) {
    if ($cmp -gt 0) {
        Write-Host "Update available! ($installedLabel -> $latestTag)" -ForegroundColor Cyan
        exit 10
    }
    Write-Host "You are already on the latest Dog Edition build ($latestTag)." -ForegroundColor Green
    exit 0
}

if ($cmp -le 0) {
    Write-Host "You are already on the latest Dog Edition build ($latestTag)." -ForegroundColor Green
    exit 0
}

$setupAsset = $latest.assets | Where-Object { $_.name -like '*_Setup.exe' } | Select-Object -First 1
$sumsAsset = $latest.assets | Where-Object { $_.name -eq 'SHA256SUMS' } | Select-Object -First 1

$tmpDir = Join-Path ([IO.Path]::GetTempPath()) ("slipstream-dog-upd-" + [Guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $tmpDir -Force | Out-Null
try {
    $setupPath = Join-Path $tmpDir $setupAsset.name
    Write-Host "Downloading $($setupAsset.name) ..."
    Invoke-WebRequest -Uri $setupAsset.browser_download_url -Headers $headers -OutFile $setupPath -TimeoutSec 240

    if ($sumsAsset) {
        $sumsPath = Join-Path $tmpDir 'SHA256SUMS'
        Invoke-WebRequest -Uri $sumsAsset.browser_download_url -Headers $headers -OutFile $sumsPath -TimeoutSec 30
        $expected = $null
        foreach ($line in (Get-Content -LiteralPath $sumsPath -Encoding UTF8)) {
            if ($line.Trim() -match '^([0-9a-fA-F]{64})\s+\*?(.+)$' -and $Matches[2].Trim() -eq $setupAsset.name) {
                $expected = $Matches[1].ToLowerInvariant()
                break
            }
        }
        if ($expected) {
            $actual = (Get-FileHash -LiteralPath $setupPath -Algorithm SHA256).Hash.ToLowerInvariant()
            if ($actual -ne $expected) {
                Write-Host "ERROR: SHA-256 mismatch ($actual != $expected)" -ForegroundColor Red
                exit 1
            }
            Write-Host "[OK] Installer SHA-256 verified ($($actual.Substring(0, 16))...)" -ForegroundColor Green
        }
    }

    Write-Host "Launching $($setupAsset.name) ..."
    $proc = Start-Process -FilePath $setupPath -PassThru -Wait
    exit $proc.ExitCode
}
finally {
    Remove-Item -LiteralPath $tmpDir -Recurse -Force -ErrorAction SilentlyContinue
}
