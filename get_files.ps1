# Downloads the runtime files StereoForge.exe needs, into its own folder:
#   onnxruntime.dll  - ONNX Runtime 1.22.0 with DirectML (runs the depth model on AMD, Intel or NVIDIA)
#   DirectML.dll     - the DirectML version that ONNX Runtime was built against
#   models\depth_anything_v2_small.onnx - Depth Anything V2 Small (Apache 2.0), about 100 MB
#   models\da3_mono_large_fp16.onnx     - Depth Anything 3 Mono Large (Apache 2.0), about 660 MB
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

$model = Join-Path $root 'models\depth_anything_v2_small.onnx'
if (-not (Test-Path $model)) {
    Write-Host 'Downloading the depth model, Depth Anything V2 Small (about 100 MB) ...'
    Invoke-WebRequest 'https://huggingface.co/onnx-community/depth-anything-v2-small/resolve/main/onnx/model.onnx' -OutFile "$model.part"
    Test-Download "$model.part" 99060839 'afb6a5c28f3b6bf1618c6e43f02073ef9dfdc70e937502d51603e57b0a1df10c'
    Move-Item "$model.part" $model -Force
} else { Write-Host 'Depth model already in place' }

# Depth Anything 3 Mono Large (Apache 2.0), 16-bit, about 660 MB: the best-quality depth model
$v3 = Join-Path $root 'models\da3_mono_large_fp16.onnx'
if (-not (Test-Path $v3)) {
    Write-Host 'Downloading Depth Anything 3 Mono Large (about 660 MB, this can take a while) ...'
    Invoke-WebRequest 'https://huggingface.co/Jens-Duttke/Depth-Anything-3-MONO-ONNX/resolve/main/da-v3-mono-large_fp16_opset21_optimized.onnx' -OutFile "$v3.part"
    Test-Download "$v3.part" 687732291 ''
    Move-Item "$v3.part" $v3 -Force
} else { Write-Host 'Depth Anything 3 already in place' }

# More depth models: Depth Anything 3 Small and Base (Apache 2.0, 518 x 518) and
# Depth Anything V2 Base and Large (CC BY-NC 4.0, personal use).
$more = @(
    @{ File = 'da3_small.onnx'; Name = 'Depth Anything 3 Small (about 100 MB)'; Size = 100704575; Sha = 'd659ca25f1c665d5c064a64294d5fd0303e456aa94bf224a7777d9682cac7a39';
       Url = @('https://huggingface.co/zerochocobo/DepthAnything3_ONNX/resolve/main/da3_small.onnx',
               'https://huggingface.co/zerochocobo/DepthAnything3_ONNX/resolve/main/models/DA3/da3_small.onnx') },
    @{ File = 'da3_base.onnx'; Name = 'Depth Anything 3 Base (about 400 MB)'; Size = 393887671; Sha = 'a2230abae51a8a07e52196e8fedc923bdd29630e9b3cc80f085964000ed573fa';
       Url = @('https://huggingface.co/zerochocobo/DepthAnything3_ONNX/resolve/main/da3_base.onnx',
               'https://huggingface.co/zerochocobo/DepthAnything3_ONNX/resolve/main/models/DA3/da3_base.onnx') },
    @{ File = 'depth_anything_v2_large_fp16.onnx'; Name = 'Depth Anything V2 Large (about 670 MB)'; Size = 668656405; Sha = '';
       Url = 'https://huggingface.co/onnx-community/depth-anything-v2-large/resolve/main/onnx/model_fp16.onnx' },
    @{ File = 'depth_anything_v2_base_fp16.onnx'; Name = 'Depth Anything V2 Base (about 200 MB)'; Size = 194570657; Sha = '822e6c12f36cd46753dcf229ce87199310533de2d533a527756b8ef30a76d158';
       Url = 'https://huggingface.co/onnx-community/depth-anything-v2-base/resolve/main/onnx/model_fp16.onnx' }
)
foreach ($m in $more) {
    $path = Join-Path $root ('models\' + $m.File)
    if (Test-Path $path) { Write-Host "$($m.Name) already in place"; continue }
    Write-Host "Downloading $($m.Name) ..."
    $ok = $false
    $err = ''
    foreach ($u in @($m.Url)) {          # try each known location in turn
        try {
            Invoke-WebRequest $u -OutFile "$path.part"
            Test-Download "$path.part" $m.Size $m.Sha
            Move-Item "$path.part" $path -Force
            $ok = $true
            break
        } catch {
            $err = $_.Exception.Message
            Remove-Item "$path.part" -ErrorAction SilentlyContinue
        }
    }
    if (-not $ok) { Write-Host "  Couldn't download it: $err" -ForegroundColor Yellow }
}

Write-Host ''
Write-Host 'Downloads done.'
