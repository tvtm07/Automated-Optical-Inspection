<# Program only the paired application and new Model 2. Never run during offline integration. #>
[CmdletBinding()]
param([string]$ProgrammerPath = '')
$ErrorActionPreference = 'Stop'
$sourceRoot = Split-Path -Parent $PSScriptRoot
$workspaceRoot = Split-Path -Parent $sourceRoot
$packageDir = Join-Path $workspaceRoot 'Binary_AOI_Model2_20261102'
$manifest = Get-Content -LiteralPath (Join-Path $packageDir 'manifest.json') -Raw -Encoding UTF8 | ConvertFrom-Json
$signedPath = Join-Path $packageDir 'uart_injection_sign.bin'
$weightsPath = Join-Path $packageDir 'model2_weights.bin'
if ((Get-FileHash -LiteralPath $signedPath -Algorithm SHA256).Hash.ToLowerInvariant() -ne $manifest.signed_sha256) { throw 'Application SHA256 mismatch.' }
if ((Get-FileHash -LiteralPath $weightsPath -Algorithm SHA256).Hash.ToLowerInvariant() -ne $manifest.model2_sha256) { throw 'Model 2 SHA256 mismatch.' }
if ($manifest.application_flash_address -ne '0x70100000' -or $manifest.load_address -ne '0x34000400' -or
    $manifest.payload_offset_bytes -ne 1024 -or $manifest.fsbl_image_copy_address -ne '0x34000000') { throw 'Invalid application/FSBL image layout.' }
if ($manifest.model2_flash_address -ne '0x70700000' -or $manifest.model2_slot_size_bytes -ne 0x100000) { throw 'Invalid Model 2 flash mapping.' }
if ((Get-Item -LiteralPath $signedPath).Length -gt 0x280000 -or
    (Get-Item -LiteralPath $weightsPath).Length -ne $manifest.model2_size_bytes -or $manifest.model2_size_bytes -gt 0x100000) { throw 'Package size exceeds its reserved slot.' }
if (-not $ProgrammerPath) { $ProgrammerPath = 'C:/Program Files/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin/STM32_Programmer_CLI.exe' }
$loader = Join-Path (Split-Path -Parent $ProgrammerPath) 'ExternalLoader/MX66UW1G45G_STM32N6570-DK.stldr'
if (-not (Test-Path -LiteralPath $ProgrammerPath) -or -not (Test-Path -LiteralPath $loader)) { throw 'STM32CubeProgrammer or board NOR loader not found.' }
function Invoke-AoiProgrammer {
    param([string[]]$Arguments)
    $savedPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        & $ProgrammerPath @Arguments
        $programmerCode = $LASTEXITCODE
    } finally { $ErrorActionPreference = $savedPreference }
    if ($programmerCode -ne 0) { throw "STM32CubeProgrammer failed ($programmerCode). Backups: $backupDir" }
}
$tag = Get-Date -Format 'yyyyMMdd_HHmmss_fff'
$backupDir = Join-Path $packageDir ('backups/' + $tag)
New-Item -ItemType Directory -Path $backupDir -Force | Out-Null
$stage = Join-Path ([IO.Path]::GetTempPath()) ('AOI_Model2_' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null
Copy-Item -LiteralPath $signedPath -Destination (Join-Path $stage 'application.bin')
Copy-Item -LiteralPath $weightsPath -Destination (Join-Path $stage 'model2.bin')
Write-Host 'Programming the paired AOI application and Model 2 only. Keep SW1/BOOT1=H, SW2/BOOT0=L.'
Write-Host 'The board must already contain the working FSBL and unchanged Model 1.'
Push-Location -LiteralPath $stage
try {
    # Both backups must finish before the first write. Relative filenames also
    # work when the project directory contains Vietnamese characters.
    Invoke-AoiProgrammer -Arguments @('-c','port=SWD','mode=UR','reset=HWrst','-el',$loader,'-u','0x70100000','2621440','application_before.bin')
    Copy-Item -LiteralPath 'application_before.bin' -Destination $backupDir
    Invoke-AoiProgrammer -Arguments @('-c','port=SWD','mode=UR','reset=HWrst','-el',$loader,'-u','0x70700000','1048576','model2_slot_before.bin')
    Copy-Item -LiteralPath 'model2_slot_before.bin' -Destination $backupDir
    Invoke-AoiProgrammer -Arguments @('-c','port=SWD','mode=UR','reset=HWrst','-el',$loader,'-w','model2.bin','0x70700000','-v')
    Invoke-AoiProgrammer -Arguments @('-c','port=SWD','mode=UR','reset=HWrst','-el',$loader,'-w','application.bin','0x70100000','-v')
    [ordered]@{ status='programmed_and_verified'; date=(Get-Date -Format o); application_sha256=$manifest.signed_sha256; model2_sha256=$manifest.model2_sha256 } |
        ConvertTo-Json | Set-Content -LiteralPath (Join-Path $backupDir 'programming_record.json') -Encoding UTF8
} finally { Pop-Location }
Write-Host "Verified both files. Backups: $backupDir"
Write-Host 'Set BOTH boot switches to L, remove ALL power for 15 seconds, reconnect and perform the image test.'
