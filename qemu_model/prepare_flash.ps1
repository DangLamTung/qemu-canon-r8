# Chuan bi flash image cho QEMU (Canon EOS R8 / DIGIC X)
#   gang100.bin  <- ROM0 64 MB @ 0xE0000000
#   gang200.bin  <- ROM1 32 MB @ 0xF0000000
#   boot00.bin   <- ROM0[0x100000 : 0x100000+0x24C0000]  (firmware ma may preload vao RAM 0x4000)
$ErrorActionPreference = "Stop"

$ws  = Split-Path -Parent $PSScriptRoot
$bak = Join-Path $ws "r8_backup"
$out = Join-Path $PSScriptRoot "flash"
New-Item -ItemType Directory -Force -Path $out | Out-Null

$rom0 = Get-ChildItem -Path $bak -Filter "R8_ICU_ROM0_*.bin" | Select-Object -First 1
$rom1 = Get-ChildItem -Path $bak -Filter "R8_ICU_ROM1_*.bin" | Select-Object -First 1

if (-not $rom0) { throw "Khong tim thay ROM0 trong $bak" }
if (-not $rom1) { throw "Khong tim thay ROM1 trong $bak" }

$d100 = Join-Path $out "gang100.bin"
$d200 = Join-Path $out "gang200.bin"
$d000 = Join-Path $out "boot00.bin"
Copy-Item $rom0.FullName $d100 -Force
Copy-Item $rom1.FullName $d200 -Force

# boot00.bin: cat tu gang100 tai offset 0x100000, dai 0x24C0000 (khop r8.c)
$off = 0x100000
$len = 0x24C0000
$bytes = [System.IO.File]::ReadAllBytes($d100)
if ($bytes.Length -lt ($off + $len)) {
    $len = $bytes.Length - $off
    "CANH BAO: ROM0 ngan hon du kien, boot00 chi lay $len bytes"
}
$slice = New-Object byte[] $len
[Array]::Copy($bytes, $off, $slice, 0, $len)
[System.IO.File]::WriteAllBytes($d000, $slice)

"gang100.bin : {0:N0} bytes  (tu {1})" -f (Get-Item $d100).Length, $rom0.Name
"gang200.bin : {0:N0} bytes  (tu {1})" -f (Get-Item $d200).Length, $rom1.Name
"boot00.bin  : {0:N0} bytes  (gang100 cat tu offset 0x{1:X}, dai 0x{2:X})" -f (Get-Item $d000).Length, $off, $len
"-> $out"
