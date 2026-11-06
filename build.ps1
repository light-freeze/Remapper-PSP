# Build Remapper inside WSL from Windows (PowerShell / Rider external tool).
#   .\build.ps1          -> make
#   .\build.ps1 clean    -> make clean
wsl.exe --cd "$PSScriptRoot" -e bash ./build.sh @args
exit $LASTEXITCODE
