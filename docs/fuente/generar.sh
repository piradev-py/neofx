# Genera docs/banner.png (2560x880, el doble de 1280x440 para pantallas nítidas) con Edge sin ventana
cd "$(dirname "$0")"; E="/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"; P="$(cygpath -w "$PWD")"
"$E" --headless=new --disable-gpu --hide-scrollbars --force-device-scale-factor=2 --window-size=1280,440 --default-background-color=00000000 --allow-file-access-from-files --virtual-time-budget=3000 --user-data-dir="$TEMP\\edge-banner" --screenshot="$P\\..\\banner.png" "file:///${P//\\//}/banner.html" 2>/dev/null
ffprobe -v error -show_entries stream=width,height -of csv=p=0 ../banner.png
