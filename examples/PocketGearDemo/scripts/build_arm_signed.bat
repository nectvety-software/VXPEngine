@echo off
rem Dong goi va KY ung dung pocket_gear.
rem   Buoc 1: build_arm.bat tao goi .vxp chua ky.
rem   Buoc 2: tools\sign_build.py ky hai ban - ban dev (khoa rieng cua project)
rem           va ban retail cert100 (mo tren may S30+ ban le, neu thay keystore).
rem Khoa rieng khong bao gio nam trong thu muc project; chi duong dan keystore qua env.
setlocal

set "PROJECT_DIR=%~dp0.."
if not defined VXPE_PYTHON set "VXPE_PYTHON=D:\MRE\VXPEngine\.venv\Scripts\python.exe"

call "%PROJECT_DIR%\scripts\build_arm.bat"
if errorlevel 1 exit /b 1

if not exist "%VXPE_PYTHON%" (
    echo Khong tim thay Python tai %VXPE_PYTHON%
    exit /b 1
)

echo.
"%VXPE_PYTHON%" "%PROJECT_DIR%\tools\sign_build.py"
if errorlevel 1 exit /b 1

echo.
echo Ket qua nam trong: %PROJECT_DIR%\build-arm-signed\main\
endlocal
