# 阶段 1 本机闭环启动脚本：平台服务 → 采集端 → 客户端
# 用法：在工程根目录执行  powershell -ExecutionPolicy Bypass -File scripts/start_local.ps1
$ErrorActionPreference = "Stop"

$root = Resolve-Path (Join-Path $PSScriptRoot "..")
$bin  = Join-Path $root "build/bin/Release"

$server   = Join-Path $bin "platform_server.exe"
$device   = Join-Path $bin "device_simulator.exe"
$client   = Join-Path $bin "monitor_client.exe"

foreach ($exe in @($server, $device, $client)) {
    if (-not (Test-Path $exe)) {
        Write-Error "未找到可执行文件：$exe，请先按 README 构建。"
        exit 1
    }
}

Write-Host "[scripts] 启动平台服务..."
Start-Process -FilePath $server -WorkingDirectory $bin

Write-Host "[scripts] 启动采集端..."
Start-Process -FilePath $device -WorkingDirectory $bin

Write-Host "[scripts] 启动客户端..."
Start-Process -FilePath $client -WorkingDirectory $bin

Write-Host "[scripts] 已按顺序发起启动（骨架阶段进程打印后即退出，属正常）。"
