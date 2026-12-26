@echo off
REM Build XboxShareCap.exe v6.2 on Windows using Visual Studio (x64 Native Tools Command Prompt)
rc /nologo /I res /fo res\app.res res\app.rc
if errorlevel 1 exit /b 1

cl /nologo /std:c++20 /O2 /GL /MT /EHsc /utf-8 /W3 ^
   /DUNICODE /D_UNICODE /DWINVER=0x0A00 /D_WIN32_WINNT=0x0A00 ^
   src\main.cpp src\config.cpp src\input_manager.cpp src\gpu_ui.cpp src\backdrop.cpp ^
   src\tray.cpp src\ui_window.cpp src\overlay.cpp src\pad_commander.cpp src\toast.cpp src\watchdog.cpp res\app.res ^
   /Fe:XboxShareCap.exe ^
   /link /SUBSYSTEM:WINDOWS /LTCG /OPT:REF /OPT:ICF ^
   user32.lib gdi32.lib d3d11.lib d2d1.lib dwrite.lib dcomp.lib dxgi.lib dwmapi.lib ^
   shell32.lib ole32.lib advapi32.lib hid.lib wtsapi32.lib uuid.lib dinput8.lib dxguid.lib

if errorlevel 1 exit /b 1
echo Build succeeded: XboxShareCap.exe
