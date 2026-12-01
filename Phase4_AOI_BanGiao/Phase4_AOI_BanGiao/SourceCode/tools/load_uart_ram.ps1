<# Load the current UART injection firmware into SRAM; leaves NOR untouched. #>
[CmdletBinding()]
param([string]$ProgrammerPath = '')
$ErrorActionPreference = 'Stop'
$sourceRoot = Split-Path -Parent $PSScriptRoot
$firmwareDir = Join-Path $sourceRoot '.uart_validation/full'
$firmwareElf = Join-Path $firmwareDir 'uart_injection.elf'
$firmwareBin = Join-Path $firmwareDir 'uart_injection.bin'
if (-not (Test-Path -LiteralPath $firmwareElf) -or -not (Test-Path -LiteralPath $firmwareBin)) {
    throw 'Build first: python tools/build_uart_firmware.py'
}
if (-not $ProgrammerPath) {
    $ProgrammerPath = 'C:/Program Files/STMicroelectronics/STM32Cube/STM32CubeProgrammer/bin/STM32_Programmer_CLI.exe'
}
if (-not (Test-Path -LiteralPath $ProgrammerPath)) {
    throw 'Specify -ProgrammerPath with the STM32_Programmer_CLI.exe location.'
}
$vectorBytes = [IO.File]::ReadAllBytes($firmwareBin)
$firmwareMsp = 'MSP=0x{0:X8}' -f [BitConverter]::ToUInt32($vectorBytes, 0)
$firmwarePc = 'PC=0x{0:X8}' -f [BitConverter]::ToUInt32($vectorBytes, 4)
Write-Host 'Loading SRAM. Keep SW1 in development mode. NOR is preserved.'
& $ProgrammerPath -c port=SWD mode=UR reset=HWrst -hardRst -d $firmwareElf --coreReg $firmwareMsp $firmwarePc -run
if ($LASTEXITCODE -ne 0) { throw 'SRAM load failed.' }
Write-Host 'Running. Use send_image.py with the ST-LINK COM port.'
