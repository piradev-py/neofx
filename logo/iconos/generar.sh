#!/usr/bin/env bash
# Genera los iconos a partir del logo del usuario y de neofx-mini.svg. Necesita Edge y ffmpeg.
set -e
cd "$(dirname "$0")"
aqui=$(cygpath -m "$PWD"); tmp=$(mktemp -d); t=$(cygpath -m "$tmp")
edge="/c/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"

# Simbolo: el logo recortado sin el texto, con el final de la cinta desvanecido.
cat > "$tmp/simbolo.html" <<EOF
<body style="margin:0"><svg width="1024" height="1024" viewBox="22 -45 700 700">
<defs><clipPath id="c"><path d="M-90-60H690V200L668 330 652 400 645 460 662 490 670 507H1000V700H-90Z"/></clipPath>
<linearGradient id="g" gradientUnits="userSpaceOnUse" x1="625" y1="0" x2="712" y2="0"><stop stop-color="#fff"/><stop offset="1" stop-color="#000"/></linearGradient>
<mask id="m" maskUnits="userSpaceOnUse" x="-90" y="-60" width="1200" height="900"><path fill="#fff" d="M-90-60H1100V482H-90Z"/><path fill="url(#g)" d="M-90 482H1100V900H-90Z"/></mask></defs>
<g clip-path="url(#c)"><g mask="url(#m)"><image href="file:///$aqui/../usuario/neofx-v2.png" x="-90" y="-60" width="2170" height="725"/></g></g></svg></body>
EOF
echo "<body style='margin:0'><img src='file:///$aqui/neofx-mini.svg' width=1024 height=1024></body>" > "$tmp/mini.html"
for n in simbolo mini; do
	"$edge" --headless=new --disable-gpu --no-first-run --user-data-dir="$t/p-$n" --hide-scrollbars --default-background-color=00000000 \
		--window-size=1024,1024 --screenshot="$t/$n.png" "file:///$t/$n.html" >/dev/null 2>&1 &
done
wait
for n in simbolo mini; do [ -s "$tmp/$n.png" ] || { echo "no se genero $n" >&2; exit 1; }; done

# Premultiplicar antes de reducir evita el halo en los bordes transparentes.
reducir() { ffmpeg -v error -y -i "$t/$1.png" -vf "format=rgba,premultiply=inplace=1,scale=$2:$2:flags=lanczos,unpremultiply=inplace=1" -frames:v 1 "neofx-$2.png"; }
for s in 512 256 128 64 48; do reducir simbolo $s; done
for s in 32 24 16; do reducir mini $s; done

# 256 en PNG y el resto en BMP: asi lo aceptan tambien los creadores de instaladores antiguos.
ffmpeg -v error -y -i neofx-256.png -i neofx-64.png -i neofx-48.png -i neofx-32.png -i neofx-24.png -i neofx-16.png \
	-map 0 -map 1 -map 2 -map 3 -map 4 -map 5 -c:v bmp -pix_fmt bgra -c:v:0 png -pix_fmt:v:0 rgba neofx.ico
rm -rf "$tmp"
echo "iconos listos"
