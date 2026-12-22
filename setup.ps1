# Downloads what StereoForge needs to build and run:
#   - ONNX Runtime with DirectML (runs the depth model on any DirectX 12 GPU, AMD included)
#   - DirectML, the version ONNX Runtime was built against
#   - Depth Anything V2 Small as ONNX (Apache 2.0), about 100 MB
# Safe to run again: it skips what is already there.

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'     # much faster downloads
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$root = $PSScriptRoot
$tp = Join-Path $root 'third_party'
$models = Join-Path $root 'models'
New-Item -ItemType Directory -Force -Path $tp, $models | Out-Null

function Get-LatestStable([string]$id) {
    $idx = Invoke-RestMethod "https://api.nuget.org/v3-flatcontainer/$($id.ToLower())/index.json"
    return ($idx.versions | Where-Object { $_ -notmatch '-' } | Select-Object -Last 1)
}

function Get-NuGetPackage([string]$id, [string]$version, [string]$dest) {
    if (Test-Path (Join-Path $dest '.done')) { Write-Host "$id already downloaded"; return }
    $lid = $id.ToLower()
    $url = "https://api.nuget.org/v3-flatcontainer/$lid/$version/$lid.$version.nupkg"
    $zip = Join-Path $env:TEMP "$lid.$version.zip"
    Write-Host "Downloading $id $version ..."
    Invoke-WebRequest $url -OutFile $zip
    if (Test-Path $dest) { Remove-Item $dest -Recurse -Force }
    Expand-Archive $zip $dest -Force
    Remove-Item $zip -Force
    Set-Content (Join-Path $dest '.done') $version
}

# ONNX Runtime + DirectML
$ortDir = Join-Path $tp 'onnxruntime'
if (-not (Test-Path (Join-Path $ortDir '.done'))) {
    Get-NuGetPackage 'Microsoft.ML.OnnxRuntime.DirectML' '1.22.0' $ortDir   # matches the headers the code was checked against
} else { Write-Host 'ONNX Runtime already downloaded' }

$dmlDir = Join-Path $tp 'directml'
if (-not (Test-Path (Join-Path $dmlDir '.done'))) {
    $dmlVer = $null
    $nuspec = Get-ChildItem $ortDir -Filter *.nuspec | Select-Object -First 1
    if ($nuspec) {
        [xml]$x = Get-Content $nuspec.FullName
        $dep = $x.SelectNodes("//*[local-name()='dependency']") | Where-Object { $_.id -eq 'Microsoft.AI.DirectML' } | Select-Object -First 1
        if ($dep) { $dmlVer = $dep.version.Trim('[]() ').Split(',')[0].Trim() }
    }
    if (-not $dmlVer) { $dmlVer = Get-LatestStable 'Microsoft.AI.DirectML' }
    Get-NuGetPackage 'Microsoft.AI.DirectML' $dmlVer $dmlDir
} else { Write-Host 'DirectML already downloaded' }

# The depth model
$model = Join-Path $models 'depth_anything_v2_small.onnx'
if (-not (Test-Path $model)) {
    Write-Host 'Downloading the depth model, Depth Anything V2 Small (about 100 MB) ...'
    Invoke-WebRequest 'https://huggingface.co/onnx-community/depth-anything-v2-small/resolve/main/onnx/model.onnx' -OutFile "$model.part"
    Move-Item "$model.part" $model -Force
} else { Write-Host 'Depth model already downloaded' }

Write-Host 'All downloads done.'
