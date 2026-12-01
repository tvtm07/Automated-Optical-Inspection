param(
    [string]$Compiler,
    [string]$WorkRoot = 'D:\AOI_Training_Runtime\model2_codegen'
)
$ErrorActionPreference = 'Stop'
$model = Join-Path $PSScriptRoot 'model2_float_PerChannel_quant_calibration_data_npz_1.onnx'
if (-not (Test-Path -LiteralPath $model)) { throw "Missing model: $model" }
$expected = '7EEF0239C3191BFA33288024AF9CC1C1985A9FC77E8FC1915A4FE4378D371C50'
if ((Get-FileHash -LiteralPath $model -Algorithm SHA256).Hash -ne $expected) {
    throw 'Model hash changed: revalidate the model and update the recorded hash first.'
}
if (-not $Compiler) {
    $cmd = Get-Command stedgeai.exe -ErrorAction SilentlyContinue
    if ($cmd) { $Compiler = $cmd.Source }
}
if (-not $Compiler -or -not (Test-Path -LiteralPath $Compiler)) {
    throw 'ST Edge AI Core not found. Pass -Compiler <full path to Utilities\windows\stedgeai.exe>. Install STM32 MCU and ST Neural-ART modules first.'
}
$Compiler = (Resolve-Path -LiteralPath $Compiler).Path
$stamp = Get-Date -Format 'yyyyMMdd_HHmmss'
$run = Join-Path $WorkRoot $stamp
if (Test-Path -LiteralPath $run) { throw "Run directory already exists: $run" }
New-Item -ItemType Directory -Path $run -Force | Out-Null
$localModel = Join-Path $run 'model2_int8.onnx'
Copy-Item -LiteralPath $model -Destination $localModel
$output = Join-Path $run 'generated'
$workspace = Join-Path $run 'workspace'
$argsList = @('generate','--model',$localModel,'--name','network_cls',
    '--target','stm32n6','--st-neural-art','--input-data-type','int8',
    '--output-data-type','int8','--inputs-ch-position','chfirst',
    '--c-api','st-ai','--pack','gcc','--output',$output,'--workspace',$workspace)
$metadata = [ordered]@{
    compiler = $Compiler
    model_sha256 = $expected
    arguments = $argsList
    board = 'STM32N6570-DK'
    status = 'running'
    memory_pool = 'compiler default: standalone generation, integration mapping still required'
}
$metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $run 'generation_command.json') -Encoding UTF8
$savedActionPreference = $ErrorActionPreference
try {
    $ErrorActionPreference = 'Continue'
    & $Compiler --version 2>&1 | Tee-Object -FilePath (Join-Path $run 'compiler_version.txt')
    $versionCode = $LASTEXITCODE
} finally { $ErrorActionPreference = $savedActionPreference }
if ($versionCode -ne 0) { throw 'Cannot query compiler version.' }
Write-Host "Output directory: $run"
try {
    $ErrorActionPreference = 'Continue'
    & $Compiler @argsList 2>&1 | Tee-Object -FilePath (Join-Path $run 'generation.log')
    $code = $LASTEXITCODE
} finally { $ErrorActionPreference = $savedActionPreference }
if ($code -ne 0) {
    $metadata.status = 'failed'
    $metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $run 'generation_command.json') -Encoding UTF8
    throw "ST Edge AI generation failed (exit $code). Check $run\generation.log"
}
$cFiles = Get-ChildItem -LiteralPath $output -Filter '*.c' -Recurse -File
if (-not $cFiles) { throw 'Compiler reported success but no generated C files were found.' }
$metadata.status = 'generated'
$metadata | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $run 'generation_command.json') -Encoding UTF8
Write-Host 'C generation completed. The AOI firmware and board have not been modified.'
Write-Host 'Before integration: inspect new runtime/API, memory pools, INT8 scales/zero points and model CRC/size.'
Write-Host "Generated files: $output"
