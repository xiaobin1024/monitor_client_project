@echo off
chcp 65001 >nul
rem 双击包装：调用同目录的 run_tests.ps1，透传参数（如 -Config Debug -Filter codec）
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0run_tests.ps1" %*
echo.
pause
