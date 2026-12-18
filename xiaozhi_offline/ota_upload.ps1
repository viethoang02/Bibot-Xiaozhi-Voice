param(
    [string]$HostIp = "192.168.10.1"
)

$ErrorActionPreference = "Stop"
$binPath = Join-Path $PSScriptRoot "build\xiaozhi_offline.bin"

if (-not (Test-Path $binPath)) {
    throw "Khong tim thay file firmware: $binPath. Hay chay 'idf.py build' truoc!"
}

$sizeMB = [math]::Round((Get-Item $binPath).Length / 1MB, 2)
Write-Host "Dang nap OTA ($sizeMB MB) toi http://$HostIp/ota ..." -ForegroundColor Cyan

curl.exe --fail-with-body --progress-bar -X POST --data-binary "@$binPath" "http://$HostIp/ota"
if ($LASTEXITCODE -ne 0) {
    throw "Nap OTA that bai (exit code $LASTEXITCODE). Kiem tra da ket noi Wi-Fi Bibot-OTA (192.168.10.1) hoac HappyDuck chua."
}
Write-Host "`nNap OTA thanh cong! ESP32-S3 dang tu khoi dong lai vao firmware moi." -ForegroundColor Green
