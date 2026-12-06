#!/usr/bin/env bash
# AxsOS görünüm paketi testi: kurar, tema/simge/duvar kâğıdı dosyalarını ve axsos-gorunum aracını denetler.
. "$(dirname "$0")/common.sh"
DEB="$OUT/axsos-gorunum.deb"
[ -f "$DEB" ] || die "paket yok: ./build.sh gorunum"
log "Kuruluyor: $(basename "$(ls "$OUT"/axsos-gorunum_*_all.deb)")"
sudo apt-get install -y -q "$DEB" >/dev/null || die "paket kurulamadı"
for f in /usr/share/themes/AxsOS/gtk-3.0/gtk.css /usr/share/themes/AxsOS/gtk-4.0/gtk.css \
         /usr/share/themes/AxsOS/cinnamon/cinnamon.css /usr/share/themes/AxsOS/metacity-1/metacity-theme-3.xml \
         /usr/share/icons/AxsOS/index.theme /usr/share/icons/AxsOS/48x48/apps/axsos.png \
         /usr/share/backgrounds/axsos/axs-gecesi.jpg /usr/share/plank/themes/AxsOS/dock.theme \
         /usr/share/cinnamon-background-properties/axsos.xml /usr/bin/axsos-gorunum; do
    [ -s "$f" ] || die "eksik: $f"
done
grep -q '#8b5cf6' /usr/share/themes/AxsOS/gtk-3.0/gtk.css || die "tema vurgu rengi yok"
grep -q 'C_axs_close' /usr/share/themes/AxsOS/metacity-1/metacity-theme-3.xml || die "pencere düğmeleri yok"
[ "$(find /usr/share/icons/AxsOS -name '*.png' | wc -l)" -gt 500 ] || die "simgeler eksik"
bash -n /usr/bin/axsos-gorunum || die "axsos-gorunum sözdizimi"
axsos-gorunum yardim | grep -q geri-al || die "axsos-gorunum yardım"
log "AxsOS görünüm paketi testi geçti ($(find /usr/share/icons/AxsOS -name '*.png' | wc -l) simge)"
