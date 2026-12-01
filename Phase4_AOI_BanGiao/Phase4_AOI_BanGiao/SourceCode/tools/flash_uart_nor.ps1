<# Flash only the current UART application. Preserve FSBL and both models. #>
[CmdletBinding()]
param([string]$ProgrammerPath = '')
$ErrorActionPreference = 'Stop'
$sourceRoot = Split-Path -Parent $PSScriptRoot
$workspaceRoot = Split-Path -Parent $sourceRoot
$packageDir = Join-Path $workspaceRoot 'Binary_UART_ImageInjection'
$signedPath = Join-Path $packageDir 'uart_injection_sign.bin'
$manifest = Get-Content -LiteralPath (Join-Path $packageDir 'manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
$actualHash = (Get-FileHash -LiteralPath $signedPath -Algorithm SHA256).Hash.ToLowerInvariant()
if ($actualHash -ne $manifest.signed_sha256) { throw 'Signed firmware SHA256 mismatch. Re-package first.' }
if ((Get-Item -LiteralPath $signedPath).Length -gt 0x280000) { throw 'Application overlaps Model 1 weights.' }
if ($manifest.application_flash_address -ne '0x70100000' -or $manifest.load_address -ne '0x34000400') {
    throw 'Unexpected image layout for this board.'
}
if ($manifest.payload_offset_bytes -ne 1024 -or $manifest.fsbl_image_copy_address -ne '0x34000000') {
    throw 'This FSBL requires the application vector at signed-image offset 0x400. Re-package with -align.'
}
if (-not $ProgrammerPath) {
    $ProgrammerPath = 'C:/Program Files/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin/STM32_Programmer_CLI.exe'
}
$loader = Join-Path (Split-Path -Parent $ProgrammerPath) 'ExternalLoader/MX66UW1G45G_STM32N6570-DK.stldr'
if (-not (Test-Path -LiteralPath $ProgrammerPath) -or -not (Test-Path -LiteralPath $loader)) {
    throw 'Specify -ProgrammerPath for an installation with the STM32N6570-DK NOR loader.'
}
$backupDir = Join-Path $packageDir 'backups'
New-Item -ItemType Directory -Path $backupDir -Force | Out-Null
$backupPath = Join-Path $backupDir ('application_' + (Get-Date -Format 'yyyyMMdd_HHmmss_fff') + '.bin')
Write-Host 'Keep SW1/BOOT1 in development mode (H) during programming.'
& $ProgrammerPath -c port=SWD mode=UR reset=HWrst -el $loader -u 0x70100000 2621440 $backupPath
if ($LASTEXITCODE -ne 0) { throw 'Application backup failed. Nothing was written.' }
& $ProgrammerPath -c port=SWD mode=UR reset=HWrst -el $loader -w $signedPath 0x70100000 -v
if ($LASTEXITCODE -ne 0) { throw 'NOR programming/verification failed.' }
Write-Host 'Verified. Set BOTH SW1/BOOT1 and SW2/BOOT0 to L (flash boot).'
Write-Host 'Disconnect ALL power for 15 seconds, then reconnect.'
