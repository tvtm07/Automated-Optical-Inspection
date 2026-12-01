<#
    Nap firmware AOI vao STM32N6570-DK.

        nap.ps1 -Mode ram    nap vao SRAM qua SWD, chay ngay, mat khi tat nguon
        nap.ps1 -Mode nor    ghi vao NOR, bo tu chay moi lan cap dien

    Khong hard-code duong dan cong cu ST: moi may cai mot cho khac nhau nen
    script tu di tim STM32_Programmer_CLI.exe. Neu tim khong ra thi bao ro chu
    khong chet giua chung.

    Che do ram khong can toolchain: entry point va MSP doc thang tu header cua
    anh da ky (aoi_app_sign.bin), nen khong phu thuoc arm-none-eabi-*.
#>
[CmdletBinding()]
param(
    [ValidateSet('ram','nor')][string]$Mode = 'ram',
    [string]$ProgrammerPath = ''      # chi dinh tay neu tu dong tim khong ra
)

$ErrorActionPreference = 'Stop'
$HERE = Split-Path -Parent $MyInvocation.MyCommand.Path
$BIN  = Join-Path $HERE 'Binary_DaBuild'

function Say($m, $c = 'Gray') { Write-Host $m -ForegroundColor $c }
function Die($m) { Say ''; Say "LOI: $m" Red; Say ''; exit 1 }

# ---------------------------------------------------------------- tim cong cu
function Find-Programmer {
    if ($ProgrammerPath -and (Test-Path $ProgrammerPath)) { return $ProgrammerPath }

    $w = (Get-Command STM32_Programmer_CLI.exe -ErrorAction SilentlyContinue)
    if ($w) { return $w.Source }

    $roots = @()
    foreach ($d in (Get-PSDrive -PSProvider FileSystem | Where-Object { $_.Used -ne $null }).Name) {
        $roots += "${d}:\Program Files\STMicroelectronics\STM32Cube\STM32CubeProgrammer\bin"
        $roots += "${d}:\Program Files (x86)\STMicroelectronics\STM32Cube\STM32CubeProgrammer\bin"
        $roots += "${d}:\ST\STM32CubeProgrammer\bin"
        $roots += "${d}:\app\STM32CubeProgrammer\bin"
    }
    foreach ($r in $roots) {
        $p = Join-Path $r 'STM32_Programmer_CLI.exe'
        if (Test-Path $p) { return $p }
    }

    # trong cac ban cai STM32CubeIDE (plugin cubeprogrammer, ten co hau to phien ban)
    foreach ($d in (Get-PSDrive -PSProvider FileSystem | Where-Object { $_.Used -ne $null }).Name) {
        foreach ($base in @("${d}:\ST", "${d}:\app", "${d}:\Program Files\ST", "${d}:\STM32CubeIDE")) {
            if (-not (Test-Path $base)) { continue }
            $hit = Get-ChildItem $base -Recurse -Filter 'STM32_Programmer_CLI.exe' `
                      -ErrorAction SilentlyContinue -Depth 6 | Select-Object -First 1
            if ($hit) { return $hit.FullName }
        }
    }
    return $null
}

$CLI = Find-Programmer
if (-not $CLI) {
    Die @"
Khong tim thay STM32_Programmer_CLI.exe tren may nay.

Can cai mot trong hai:
  - STM32CubeProgrammer  https://www.st.com/en/development-tools/stm32cubeprog.html
  - hoac STM32CubeIDE    (da bao gom san)

Neu da cai roi ma script van khong thay, chi duong dan tay:
    nap.ps1 -Mode $Mode -ProgrammerPath "D:\duong\dan\STM32_Programmer_CLI.exe"
"@
}
Say "Cong cu  : $CLI" DarkGray

$EL = Join-Path (Split-Path $CLI) 'ExternalLoader\MX66UW1G45G_STM32N6570-DK.stldr'
if ($Mode -eq 'nor' -and -not (Test-Path $EL)) {
    Die "Khong thay external loader:`n  $EL`nBan STM32CubeProgrammer nay thieu loader cho NOR cua STM32N6570-DK."
}

foreach ($f in @('aoi_app.elf','aoi_app_sign.bin','ai_fsbl.hex','network_data.hex','network_cls_data.hex')) {
    if (-not (Test-Path (Join-Path $BIN $f))) { Die "Thieu file $f trong Binary_DaBuild\" }
}

# ---------------------------------------------------------------- kiem tra bo
Say ''
Say '=== Tim board ===' Cyan
$probe = & $CLI -l 2>&1
$found = ($probe -match 'STM32N6570-DK') -or ($probe -match 'ST-LINK SN')
if (-not $found) {
    Die @"
Khong thay ST-LINK nao.

Kiem tra:
  - cap USB-C cam vao cong ST-LINK (CN6), khong phai cong camera
  - board da cap nguon
  - khong co STM32CubeIDE hay PuTTY nao dang giu ST-LINK
"@
}
($probe | Select-String 'Board Name|ST-LINK SN|^Port: COM') | ForEach-Object { Say ("  " + $_.ToString().Trim()) }

# --------------------------------------------------------------------- NAP
if ($Mode -eq 'ram') {
    # Entry point va MSP lay tu header anh da ky - khong can toolchain.
    # Header v2.3: entry @0x70. Payload bat dau ngay sau header 584 byte,
    # word dau cua payload la MSP ban dau (word 0 cua bang vector).
    $sg  = [System.IO.File]::ReadAllBytes((Join-Path $BIN 'aoi_app_sign.bin'))
    $ep  = '0x{0:X8}' -f [BitConverter]::ToUInt32($sg, 0x70)
    $msp = '0x{0:X8}' -f [BitConverter]::ToUInt32($sg, 584)

    Say ''
    Say '=== Nap vao SRAM (tam thoi) ===' Cyan
    Say "  entry point $ep   MSP $msp"
    Say '  Cong tac SW1 (cai duoi) phai o ben PHAI = development.'
    Say ''
    & $CLI -c port=SWD mode=UR reset=HWrst -hardRst -d (Join-Path $BIN 'aoi_app.elf') `
           --coreReg "MSP=$msp" "PC=$ep" -run
    if ($LASTEXITCODE -ne 0) { Die 'Nap that bai. Xem muc "Khi gap su co" trong DOC_TRUOC.md.' }

    Say ''
    Say 'XONG. Firmware dang chay.' Green
    Say '  Man hinh se hien preview sau vai giay (camera can vai giay de enumerate).'
    Say '  Console: COM9 (hoac cong ST-LINK o tren), 921600 8N1.'
    Say '  Bam USER1 de chup va giam dinh; bam lan nua de ve preview.'
    Say ''
    Say 'Luu y: ban nay nam trong SRAM, MAT khi tat nguon. Chay lai script la co lai.' Yellow
    exit 0
}

# --------------------------------------------------------------------- NOR
Say ''
Say '=== Ghi vao NOR (thuong tru) ===' Cyan
Say '  Cong tac SW1 (cai duoi) phai o ben PHAI = development.'
Say '  Chi o che do do moi ghi duoc NOR. Ben TRAI la de CHAY, khong phai de ghi.'
Say ''

$steps = @(
    @{ n = 'FSBL           -> 0x70000000'; a = @('-w', (Join-Path $BIN 'ai_fsbl.hex')) },
    @{ n = 'Application    -> 0x70100000'; a = @('-w', (Join-Path $BIN 'aoi_app_sign.bin'), '0x70100000') },
    @{ n = 'Model 1 weights-> 0x70380000'; a = @('-w', (Join-Path $BIN 'network_data.hex')) },
    @{ n = 'Model 2 weights-> 0x70700000'; a = @('-w', (Join-Path $BIN 'network_cls_data.hex')) }
)
foreach ($s in $steps) {
    Say ("--- " + $s.n)
    $out = & $CLI -c port=SWD mode=UR reset=HWrst -hardRst -el $EL @($s.a) -v 2>&1
    $ok = [bool]($out -match 'Download verified successfully')
    if (-not $ok) {
        $out | Select-Object -Last 12 | ForEach-Object { Say ("    " + $_) }
        Die "Buoc nay khong bao 'Download verified successfully'. NOR co the dang ghi do dang - chay lai script."
    }
    Say '    Download verified successfully' Green
}

Say ''
Say 'XONG. Ca 4 vung da ghi va verify.' Green
Say ''
Say 'TIEP THEO:' Yellow
Say '  1. Gat CA SW1/BOOT1 va SW2/BOOT0 sang L (ben TRAI) = boot from flash.'
Say '  2. RUT CA HAI cap USB-C, cho 15 giay, cam lai.'
Say '     Bat buoc rut han. Chi reset thoi thi NPU se loi o lan suy luan dau tien.'
Say '  3. Board tu chay moi lan cap dien, khong can laptop.'
exit 0
