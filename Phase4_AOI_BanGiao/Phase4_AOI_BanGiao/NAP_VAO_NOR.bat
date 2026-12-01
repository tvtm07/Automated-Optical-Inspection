@echo off
REM ---------------------------------------------------------------------------
REM Ghi firmware + trong so NN vao NOR. Board tu chay moi lan cap dien.
REM Mat khoang 40 giay (trong so Model 1 nang 8.6 MB).
REM
REM Cong tac SW1 (cai duoi) phai o ben PHAI = development (DEV_BOOT) KHI GHI.
REM Ghi xong moi gat sang TRAI (chay tu flash) va rut dien 15 giay.
REM Da kiem chung 2 lan rieng biet tren board nay (2026-10-07): gat PHAI thi
REM doc/ghi NOR qua STM32_Programmer_CLI thanh cong; gat TRAI bao loi
REM "failed to read the requested memory content" moi lan. Tai lieu goc
REM (DOC_TRUOC.md) ghi nguoc - co the sai hoac danh cho lo hang board khac.
REM ---------------------------------------------------------------------------
chcp 65001 >nul 2>&1
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0nap.ps1" -Mode nor %*
echo.
pause
