#requires -Version 7.2
# Install the SDKs into a temporary hosted Windows runner.
param([ValidateSet('CPU','CUDA')] [string]$Backend)
$ErrorActionPreference='Stop'
if (!$env:RUNNER_TEMP -or !$env:GITHUB_ENV) { throw 'For local builds, run build.ps1.' }
python -m pip install --disable-pip-version-check aqtinstall==3.3.0
if ($LASTEXITCODE) { exit $LASTEXITCODE }
python -m aqt install-qt windows desktop 6.8.3 win64_msvc2022_64 --archives qtbase --outputdir "$env:RUNNER_TEMP\Qt"
if ($LASTEXITCODE) { exit $LASTEXITCODE }
"QT_ROOT_DIR=$env:RUNNER_TEMP\Qt\6.8.3\msvc2022_64" >> $env:GITHUB_ENV

if ($Backend -eq "CUDA") {
    # NVIDIA redistrib_12.8.1.json, windows-x86_64. No driver or GPU required.
    $base = 'https://developer.download.nvidia.com/compute/cuda/redist'
    $parts = @{
      'cuda_nvcc-12.8.93'   = '9fdc70b4271ed9aad4d64cd7076a7d96ec36512d074b9995fe638de669197391'
      'cuda_cudart-12.8.90' = '4a39058fd8519444a81cfc7ae055d136f48d1a31ffa41ae255b35b2edd61e13b'
      'cuda_cccl-12.8.90'   = 'bd8548fa1ae82f92910bebc3079e14bd58c5a92aa64596d46bd610a478cb39d7'
    }
    $cuda = "$env:RUNNER_TEMP\cuda"
    New-Item -ItemType Directory "$cuda\licenses" -Force | Out-Null
    foreach ($key in $parts.Keys) {
      $name, $version = $key.Split('-')
      $file = "$name-windows-x86_64-$version-archive.zip"
      $zip = "$env:RUNNER_TEMP\$file"
      Invoke-WebRequest "$base/$name/windows-x86_64/$file" -OutFile $zip
      if ((Get-FileHash $zip).Hash -ne $parts[$key]) { throw "Bad SHA256: $file" }
      tar.exe -xf $zip -C $cuda --strip-components 1
      if ($LASTEXITCODE) { exit $LASTEXITCODE }
      if (Test-Path "$cuda\LICENSE") { Move-Item "$cuda\LICENSE" "$cuda\licenses\$name.txt" }
    }
    "CUDA_PATH=$cuda" >> $env:GITHUB_ENV
}
