@echo off
rem Launches APF2K8 Recomp in a 1280x720 window with XInput + SDL3 controller support.
setlocal
set "ROOT=%~dp0.."
for %%I in ("%ROOT%") do set "ROOT=%%~fI"
cd /d "%ROOT%"

if exist "apf2k8.exe" (
  set "EXE=apf2k8.exe"
) else (
  set "EXE=build\apf2k8.exe"
)

if exist "mods" (
  set "APF_MODS=%ROOT%\mods"
  set "APF_MODS_LOG=%ROOT%\run\mods.log"
)

"%EXE%" "--app.root=%ROOT%\run" "--title.game_root=%ROOT%\input" --ui.fullscreen=false --hid.drivers=xinput,sdl3 --hid.mnk_mode=true --runtime.title_memory_mb=0 %*
