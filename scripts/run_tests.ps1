# 一键测试脚本：配置（启用测试）→ 编译 → CTest 运行
# 用法：
#   powershell -ExecutionPolicy Bypass -File scripts/run_tests.ps1
#   powershell -ExecutionPolicy Bypass -File scripts/run_tests.ps1 -Config Debug
#   powershell -ExecutionPolicy Bypass -File scripts/run_tests.ps1 -Filter codec
# 参数：
#   -Config Release|Debug  构建类型，默认 Release
#   -Filter <正则>         只运行用例名匹配的 CTest 用例（透传给 ctest -R）
param(
    [ValidateSet("Release", "Debug")]
    [string]$Config = "Release",
    [string]$Filter = ""
)

$ErrorActionPreference = "Stop"

$root  = Resolve-Path (Join-Path $PSScriptRoot "..")
$build = Join-Path $root "build"

# vcpkg 工具链：优先环境变量 VCPKG_ROOT，否则用本机已知路径；
# 找不到时不中止，GTest 由 tests/CMakeLists.txt 的 GTest_DIR 兜底定位。
$vcpkgRoot = if ($env:VCPKG_ROOT) { $env:VCPKG_ROOT } else { "D:/Projects/gettest/vcpkg" }
$toolchain = Join-Path $vcpkgRoot "scripts/buildsystems/vcpkg.cmake"

if (Test-Path $toolchain) {
    $toolchainArg = @("-DCMAKE_TOOLCHAIN_FILE=$toolchain")
} else {
    Write-Warning "未找到 vcpkg 工具链：$toolchain（按兜底路径定位 GTest）"
    $toolchainArg = @()
}

Write-Host "[tests] 1/3 配置工程（BUILD_TESTING=ON, $Config）..."
& cmake -S $root -B $build -G "Visual Studio 17 2022" -A x64 `
    -DBUILD_TESTING=ON @toolchainArg
if ($LASTEXITCODE -ne 0) { Write-Error "CMake 配置失败"; exit 1 }

Write-Host "[tests] 2/3 编译（$Config）..."
& cmake --build $build --config $Config
if ($LASTEXITCODE -ne 0) { Write-Error "编译失败"; exit 1 }

Write-Host "[tests] 3/3 运行 CTest..."
$ctestArgs = @("--test-dir", $build, "-C", $Config, "--output-on-failure")
if ($Filter -ne "") { $ctestArgs += @("-R", $Filter) }
& ctest @ctestArgs
if ($LASTEXITCODE -ne 0) { Write-Error "测试未通过"; exit 1 }

Write-Host "[tests] 全部测试通过。"
