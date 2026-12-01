@echo off
REM ---------------------------------------------------------------------------
REM Nap firmware vao SRAM qua SWD. Chay ngay, MAT khi tat nguon.
REM Dung cai nay de thu lan dau: nhanh, khong dong den NOR, khong rui ro.
REM Cong tac SW1 (cai duoi) phai o ben PHAI = development (kiem chung thuc te
REM tren board nay 2026-10-07, nguoc voi ghi chu cu).
REM ---------------------------------------------------------------------------
chcp 65001 >nul 2>&1
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0nap.ps1" -Mode ram %*
echo.
pause
