@echo off
setlocal EnableExtensions DisableDelayedExpansion
title openNoxon - BCD erstellen
pushd "%~dp0" || (
    echo Der openNoxon-Ordner konnte nicht geoeffnet werden.
    pause
    exit /b 1
)

set "result=1"
if not exist "runtime\python.exe" (
    echo Bitte zuerst im Explorer das gesamte Windows-ZIP mit "Alle extrahieren" entpacken.
    goto done
)
if not exist "TerraTec_NOXON_90elf_Firmware_6921.zip" (
    echo Lege TerraTec_NOXON_90elf_Firmware_6921.zip in diesen Ordner.
    echo Lass das TerraTec-Paket als ZIP-Datei und starte "BCD erstellen" erneut.
    goto done
)
if exist "openNoxon-90elf-v1.4.bcd" (
    echo openNoxon-90elf-v1.4.bcd ist bereits vorhanden.
    echo Verschiebe die Datei aus diesem Ordner, um sie neu zu erstellen.
    goto done
)

"runtime\python.exe" -B "tools\prepare-bcd.py" "TerraTec_NOXON_90elf_Firmware_6921.zip"
set "result=%ERRORLEVEL%"
if "%result%"=="0" (
    echo.
    echo Fertig. Die Datei openNoxon-90elf-v1.4.bcd liegt in diesem Ordner.
) else (
    echo.
    echo Die BCD konnte nicht erstellt werden. Beachte die Meldung oben.
)

:done
echo.
pause
popd
exit /b %result%
