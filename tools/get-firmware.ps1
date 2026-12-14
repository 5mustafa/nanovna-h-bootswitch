# SD kart dosyalarını resmî sürüm sayfalarından indirir ve SHA-256 ile doğrular.
# Kullanım (PowerShell):  .\tools\get-firmware.ps1
$ErrorActionPreference = 'Stop'
$dst = Join-Path $PSScriptRoot '..\SD-kart'
New-Item -ItemType Directory -Force $dst | Out-Null
$files = @(
  @{ Name = 'STOCK.BIN';
     Url  = 'https://github.com/DiSlord/NanoVNA-D/releases/download/v1.2.46/NanoVNA.H.v1.2.46.bin';
     Sha  = 'f0c4d310e960420fa3b5ed485a52285e6b280d1a3535c3992ac824499c1de56f' },
  @{ Name = 'DIPSTICK.BIN';
     Url  = 'https://github.com/HamRadioDude/NanoVNA-DipStick/releases/download/lite-0.16/NanoVNA-H_DipStick-Lite-0.16.bin';
     Sha  = 'a24ab88b63082e7380eaf708966eb106b436fc90616df83758172b6130ad744d' }
)
foreach ($f in $files) {
  $out = Join-Path $dst $f.Name
  Invoke-WebRequest -Uri $f.Url -OutFile $out -UseBasicParsing
  $h = (Get-FileHash $out -Algorithm SHA256).Hash.ToLower()
  if ($h -ne $f.Sha) { Remove-Item $out; throw "$($f.Name): SHA-256 uyuşmuyor ($h)" }
  Write-Host "$($f.Name) hazır ($((Get-Item $out).Length) bayt)"
}
Write-Host "Bu iki dosyayı FAT16/FAT32 SD kartın köküne kopyalayın."
