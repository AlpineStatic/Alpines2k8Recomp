@echo off
rem Launches APF2K8 Recomp fullscreen at 2x draw scale using the ROV render target path to avoid green wall specks.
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

"%EXE%" "--app.root=%ROOT%\run" "--title.game_root=%ROOT%\input" --ui.fullscreen=true --gpu.resolution_scale_x=2 --gpu.resolution_scale_y=2 --gpu.anisotropic_override=5 --gpu.d3d12.render_target_path=rov --hid.drivers=xinput,sdl3 --hid.mnk_mode=true --runtime.title_memory_mb=0 %*
if not "%errorlevel%"=="0" (
  echo.
  echo The game closed with an error. Check the newest file in run\logs.
  pause
)
