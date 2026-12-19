@echo off
rem Builds the Nexus Mods copy of RouletteBM in build-nexus: nothing in it goes online (no update,
rem no WebView2 download), and dist\roulettebm-v<version>-nexus.zip. Nexus forbids downloads.
setlocal
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
cd /d "%~dp0.."
cmake -S . -B build-nexus -G Ninja -DCMAKE_BUILD_TYPE=Release -DROULETTE_NEXUS=ON || exit /b 1
cmake --build build-nexus || exit /b 1
py -3 tools\publish.py --nexus || exit /b 1
