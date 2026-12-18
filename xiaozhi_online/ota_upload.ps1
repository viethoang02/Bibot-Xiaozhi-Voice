param(
    [string]$HostIp = "",
    [int]$Port = 8080
)

$ErrorActionPreference = "Stop"
if ([string]::IsNullOrWhiteSpace($HostIp)) {
    $HostIp = Read-Host "Nhap IP cua Bibot (hien tren LCD, vd 192.168.1.85)"
}
$HostIp = $HostIp.Trim()
if ([string]::IsNullOrWhiteSpace($HostIp)) {
    throw "Chua nhap IP Bibot!"
}

$binPath = Join-Path $PSScriptRoot "build\xiaozhi.bin"
if (-not (Test-Path $binPath)) {
    throw "Khong tim thay file firmware: $binPath. Hay chay 'idf.py build' truoc!"
}

$sizeMB = [math]::Round((Get-Item $binPath).Length / 1MB, 2)
Write-Host "Dang nap OTA ($sizeMB MB) toi http://${HostIp}:${Port}/ota ..." -ForegroundColor Cyan

curl.exe --fail-with-body --progress-bar -X POST --data-binary "@$binPath" "http://${HostIp}:${Port}/ota"
if ($LASTEXITCODE -ne 0) {
    throw "Nap OTA that bai (exit code $LASTEXITCODE). Kiem tra may tinh va Bibot dang cung mang Wi-Fi."
}
Write-Host "`nNap OTA thanh cong! ESP32-S3 dang tu khoi dong lai vao firmware moi." -ForegroundColor Green
