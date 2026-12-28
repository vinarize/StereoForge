# FOR BUILDING FROM SOURCE ONLY. The release zip already has all of this; release users never run it.
# Downloads the runtime files a self-built StereoForge.exe needs, into its own folder:
#   onnxruntime.dll  - ONNX Runtime 1.22.0 with DirectML (runs the depth model on AMD, Intel or NVIDIA)
#   DirectML.dll     - the DirectML version that ONNX Runtime was built against
#   models\zipdepth_1024x576.onnx - ZipDepth HD (MIT), about 25 MB, from StereoForge's models-1 release
# Safe to run again: it skips what is already there.

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'     # much faster downloads
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$root = $PSScriptRoot
$ortVersion = '1.22.0'
$tmp = Join-Path $env:TEMP 'StereoForge-download'
New-Item -ItemType Directory -Force -Path $tmp, (Join-Path $root 'models') | Out-Null

# Checks a downloaded model before it's used: its exact size, and its SHA-256
# where known (taken from the genuine files). A mismatch deletes it.
function Test-Download([string]$path, [long]$size, [string]$sha) {
    $len = (Get-Item $path).Length
    if ($size -and $len -ne $size) { Remove-Item $path -Force; throw "wrong size ($len bytes, expected $size); deleted" }
    if ($sha) {
        $got = (Get-FileHash $path -Algorithm SHA256).Hash.ToLower()
        if ($got -ne $sha) { Remove-Item $path -Force; throw "SHA-256 doesn't match the known file; deleted" }
    }
}

# ONNX Runtime and DirectML must be Microsoft-signed (a valid Authenticode signature).
function Test-MicrosoftSigned([string]$path) {
    $sig = Get-AuthenticodeSignature $path
    if ($sig.Status -ne 'Valid' -or $sig.SignerCertificate.Subject -notmatch 'O=Microsoft Corporation') {
        Remove-Item $path -Force
        throw "$(Split-Path $path -Leaf) isn't validly signed by Microsoft ($($sig.Status)); deleted"
    }
}

function Get-NuGetPackage([string]$id, [string]$version) {
    $lid = $id.ToLower()
    $dest = Join-Path $tmp "$lid.$version"
    if (-not (Test-Path $dest)) {
        Write-Host "Downloading $id $version ..."
        $zip = "$dest.zip"
        Invoke-WebRequest "https://api.nuget.org/v3-flatcontainer/$lid/$version/$lid.$version.nupkg" -OutFile $zip
        Expand-Archive $zip $dest -Force
        Remove-Item $zip -Force
    }
    return $dest
}

if (-not (Test-Path (Join-Path $root 'onnxruntime.dll')) -or -not (Test-Path (Join-Path $root 'DirectML.dll'))) {
    $ort = Get-NuGetPackage 'Microsoft.ML.OnnxRuntime.DirectML' $ortVersion
    Copy-Item (Join-Path $ort 'runtimes\win-x64\native\*.dll') $root -Force

    $dmlVer = $null
    $nuspec = Get-ChildItem $ort -Filter *.nuspec | Select-Object -First 1
    if ($nuspec) {
        [xml]$x = Get-Content $nuspec.FullName
        $dep = $x.SelectNodes("//*[local-name()='dependency']") | Where-Object { $_.id -eq 'Microsoft.AI.DirectML' } | Select-Object -First 1
        if ($dep) { $dmlVer = $dep.version.Trim('[]() ').Split(',')[0].Trim() }
    }
    if (-not $dmlVer) { throw 'Could not tell which DirectML version ONNX Runtime needs.' }
    $dml = Get-NuGetPackage 'Microsoft.AI.DirectML' $dmlVer
    Copy-Item (Join-Path $dml 'bin\x64-win\DirectML.dll') $root -Force
    Test-MicrosoftSigned (Join-Path $root 'onnxruntime.dll')
    Test-MicrosoftSigned (Join-Path $root 'DirectML.dll')
    Write-Host "ONNX Runtime $ortVersion and DirectML $dmlVer are in place (signatures checked)."
} else { Write-Host 'ONNX Runtime and DirectML already in place' }

$model = Join-Path $root 'models\zipdepth_1024x576.onnx'
if (-not (Test-Path $model)) {
    Write-Host 'Downloading the depth model, ZipDepth HD (about 25 MB) ...'
    Invoke-WebRequest 'https://github.com/vinarize/StereoForge/releases/download/models-1/zipdepth_1024x576.onnx' -OutFile "$model.part"
    Test-Download "$model.part" 24788280 '73b25c0a8ddf3ebea53558fabb3c8b9cfef7e7a2c43aff09f085a321b4618a2d'
    Move-Item "$model.part" $model -Force
} else { Write-Host 'Depth model already in place' }

Write-Host ''
Write-Host 'Downloads done.'
