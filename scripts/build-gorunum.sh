#!/usr/bin/env bash
# Linux Mint (Cinnamon) için AxsOS görünüm paketi:  ./build.sh gorunum  →  build/out/axsos-gorunum_<sürüm>_all.deb
#   Tema "AxsOS"   : GTK 2/3/4, Cinnamon, pencere kenarları (Muffin/Metacity, Xfwm4, Openbox), libadwaita.
#                    linuxmint/mint-themes'in Mint-Y-Dark'ından AxsOS renkleriyle derlenir (GPL-3).
#   Simgeler       : "AxsOS" simge teması; uygulama simgeleri AxsDE'nin kendi çizim koduyla (mkicon).
#   Duvar kâğıtları: AxsDE'nin 5 duvar kâğıdı (wallpaper_render), Cinnamon arka plan listesinde.
#   Dock           : Plank için AxsOS teması.  Araç: axsos-gorunum (uygula / geri-al / durum).
# Gerekenler: ./build.sh axsde (stb + yazı tipleri), sassc, dpkg-deb.
. "$(dirname "$0")/common.sh"
command -v dpkg-deb >/dev/null || die "dpkg-deb yok: ./build.sh deps"
command -v sassc >/dev/null || die "sassc yok: ./build.sh deps"
STB="$BUILD/stb"
FONTS="$BUILD/fonts"
[ -f "$STB/stb_image_write.h" ] && [ -f "$FONTS/Inter.ttf" ] || die "stb/yazı tipleri yok, önce: ./build.sh axsde"
W="$BUILD/gorunum"
K="$W/kok"
MT="$BUILD/mint-themes"
G="$ROOT/mint-gorunum"

# 1) Mint temalarının kaynağı (sabit commit)
if [ ! -f "$MT/.ref-$MINT_THEMES_REF" ]; then
    log "linuxmint/mint-themes indiriliyor (${MINT_THEMES_REF:0:10})..."
    rm -rf "$MT" && git init -q "$MT"
    git -C "$MT" fetch -q --depth 1 "$MINT_THEMES_REPO" "$MINT_THEMES_REF" || die "mint-themes indirilemedi"
    git -C "$MT" -c advice.detachedHead=false checkout -q FETCH_HEAD
    touch "$MT/.ref-$MINT_THEMES_REF"
fi

rm -rf "$W" && mkdir -p "$K/DEBIAN" "$W/y"
cp -a "$MT/src/Mint-Y/." "$W/y/"
Y="$W/y"
P="$Y/variations/Purple"
[ -d "$P" ] || die "mint-themes: Purple çeşidi yok"

# 2) AxsOS renkleri: koyu lacivert zemin, mor vurgu (AxsDE: #8B5CF6)
log "AxsOS teması derleniyor (GTK 2/3/4, Cinnamon, pencere kenarları)..."
VURGU="#8b5cf6"
for f in "$Y/gtk-3.0/sass/_colors.scss" "$Y/gtk-4.0/sass/_colors.scss"; do
    sed -i -E \
        -e 's/^(\s*\$base_color:\s*)#333339;/\1#1c1c2c;/' \
        -e 's/^(\s*\$header_bg:\s*)#222226;/\1#12121c;/' \
        -e 's/^(\s*\$header_highlight:\s*)#373737;/\1#26263a;/' \
        -e 's/^(\s*\$osd_bg_color:\s*)#353535;/\1#1c1c2e;/' \
        -e 's/^(\s*\$wm_button_hover_bg:\s*)#4C4C50;/\1#2e2e46;/' \
        -e 's/^(\s*\$wm_icon_unfocused_bg:\s*)#555559;/\1#3c3c56;/' "$f"
    grep -q '#12121c' "$f" || die "tema renkleri uygulanamadı: $f"
done
sed -i -E 's/^(\s*\$bg_color:\s*)#222226;/\1#12121c;/' "$Y/cinnamon/sass/_colors.scss"
grep -q '#12121c' "$Y/cinnamon/sass/_colors.scss" || die "Cinnamon renkleri uygulanamadı"
grep -rlI --null -i '#35a854' "$Y" | xargs -0 -r sed -i 's/#35a854/'"$VURGU"'/gI'

# 3) Derle (koyu çeşit) ve topla
T="$K/usr/share/themes/AxsOS"
mkdir -p "$T"/{gtk-2.0,gtk-3.0,gtk-4.0,cinnamon,xfwm4,openbox-3}
(cd "$Y/gtk-3.0" && sassc ./sass/gtk-dark.scss "$T/gtk-3.0/gtk.css") || die "GTK 3 sass"
cp "$T/gtk-3.0/gtk.css" "$T/gtk-3.0/gtk-dark.css"
(cd "$Y/gtk-4.0" && sassc ./sass/gtk-dark.scss "$T/gtk-4.0/gtk.css") || die "GTK 4 sass"
cp "$T/gtk-4.0/gtk.css" "$T/gtk-4.0/gtk-dark.css"
(cd "$Y/cinnamon" && sassc ./sass/cinnamon-dark.scss "$T/cinnamon/cinnamon.css") || die "Cinnamon sass"
cp -R "$P/gtk-3.0/assets" "$T/gtk-3.0/"
cp -R "$P/gtk-4.0/assets" "$T/gtk-4.0/"
cp -R "$P/gtk-2.0/assets-dark" "$T/gtk-2.0/assets"
cp "$Y"/gtk-2.0/*.rc "$T/gtk-2.0/"
cp "$Y/gtk-2.0/gtkrc-dark" "$T/gtk-2.0/gtkrc"
cp "$Y/gtk-2.0/menubar-toolbar-dark.rc" "$T/gtk-2.0/menubar-toolbar.rc"
cp -R "$Y/cinnamon/common-assets" "$Y/cinnamon/dark-assets" "$T/cinnamon/"
cp -R "$Y/metacity-1" "$T/"
cp "$Y"/xfwm4-dark/themerc "$T/xfwm4/" && cp "$P"/xfwm4-dark/*.png "$T/xfwm4/"
cp "$Y/openbox-3/themerc-dark" "$T/openbox-3/themerc"
cp -R "$Y"/libadwaita-* "$Y"/libadapta-* "$T/" 2>/dev/null || true
rm -f "$T"/metacity-1/thumbnail.png
# AxsDE gibi trafik ışığı pencere düğmeleri (Muffin/Metacity çerçeveleri ve GTK başlık çubukları)
python3 "$G/metacity-trafik.py" "$T/metacity-1/metacity-theme-3.xml" || die "pencere düğmeleri"
cat "$G/gtk-ek.css" >> "$T/gtk-3.0/gtk.css"
cat "$G/gtk-ek.css" >> "$T/gtk-3.0/gtk-dark.css"
cat > "$T/index.theme" <<'EOF'
[Desktop Entry]
Type=X-GNOME-Metatheme
Name=AxsOS
Comment=AxsOS masaüstünün koyu teması (Mint-Y'den türetildi)
Encoding=UTF-8

[X-GNOME-Metatheme]
GtkTheme=AxsOS
MetacityTheme=AxsOS
IconTheme=AxsOS
CursorTheme=Bibata-Modern-Classic
ButtonLayout=close,minimize,maximize:
EOF
# Cinnamon panel ve menü: AxsOS üst çubuğu gibi yarı saydam koyu, yuvarlak köşeli menüler
cat "$G/cinnamon-ek.css" >> "$T/cinnamon/cinnamon.css"

# 4) Simgeler ve duvar kâğıtları (AxsDE'nin çizim kodu)
log "Simgeler ve duvar kâğıtları çiziliyor..."
gcc -O2 -std=gnu11 -Wall -Wextra -Werror -Wno-format-truncation -I"$ROOT/axsde" -I"$ROOT/axsde/client" \
    -isystem "$STB" -o "$W/mkicon" "$ROOT/apps/mkicon.c" "$ROOT"/axsde/{gfx,font,icons,ui,duvar}.c -lm \
    || die "mkicon derlenemedi"
export AXSDE_FONTS="$FONTS"
I="$K/usr/share/icons/AxsOS"
BOYUTLAR="16 22 24 32 48 64 96 128 256"
DIZINLER=""
# kaynak simge  →  Mint/GNOME simge adları (ilki dosya, diğerleri bağlantı)
SIMGELER='
apps ic-terminal     org.gnome.Terminal utilities-terminal gnome-terminal terminal org.xfce.terminal mate-terminal
apps ic-files        nemo system-file-manager org.gnome.Nautilus file-manager thunar caja
apps ic-studio       axs org.x.editor xed accessories-text-editor text-editor org.gnome.gedit gedit org.gnome.TextEditor pluma mousepad
apps ic-packages     mintinstall system-software-install softwarecenter org.gnome.Software gnome-software
apps ic-monitor      gnome-system-monitor org.gnome.SystemMonitor utilities-system-monitor mate-system-monitor
apps ic-settings     cinnamon-settings preferences-system preferences-desktop org.gnome.Settings gnome-control-center systemsettings xfce4-settings-manager
apps ic-about        mintwelcome help-about
apps hesap-makinesi  gnome-calculator org.gnome.Calculator accessories-calculator galculator mate-calc
apps saat            org.gnome.clocks gnome-clocks
apps takvim          org.gnome.Calendar gnome-calendar x-office-calendar
apps resim-gorucu    xviewer org.x.viewer eog org.gnome.eog image-viewer org.gnome.Loupe
apps cizim           drawing com.github.maoschanz.drawing
apps firefox         firefox firefox-esr
apps google-chrome   google-chrome
apps wta             wine winecfg
apps axs-ornekler    start-here linuxmint-logo axsos
places ic-folder     folder inode-directory user-home user-desktop folder-documents folder-download folder-music folder-pictures folder-videos folder-templates folder-publicshare
places ic-trash      user-trash user-trash-full
'
for b in $BOYUTLAR; do
    for tur in apps places; do
        d="$I/${b}x${b}/$tur"
        mkdir -p "$d"
        DIZINLER="$DIZINLER${b}x${b}/$tur,"
    done
    while read -r tur kaynak adlar; do
        [ -n "$tur" ] || continue
        set -- $adlar
        ilk="$1"; shift
        "$W/mkicon" icon "$kaynak" "$I/${b}x${b}/$tur/$ilk.png" "$b" || die "simge çizilemedi: $kaynak"
        for ad in "$@"; do ln -sf "$ilk.png" "$I/${b}x${b}/$tur/$ad.png"; done
    done <<< "$SIMGELER"
done
{
    echo "[Icon Theme]"
    echo "Name=AxsOS"
    echo "Comment=AxsOS simgeleri (AxsDE)"
    echo "Inherits=Mint-Y-Purple,Mint-Y,Yaru,Adwaita,hicolor"
    echo "Example=folder"
    echo "Directories=${DIZINLER%,}"
    for b in $BOYUTLAR; do
        for tur in apps places; do
            ctx=Applications; [ "$tur" = places ] && ctx=Places
            printf '\n[%sx%s/%s]\nSize=%s\nContext=%s\nType=Threshold\n' "$b" "$b" "$tur" "$b" "$ctx"
        done
    done
} > "$I/index.theme"

B="$K/usr/share/backgrounds/axsos"
mkdir -p "$B" "$K/usr/share/cinnamon-background-properties" "$K/usr/share/gnome-background-properties"
ADLAR=("Axs Gecesi" "Derin Okyanus" "Gün Batımı" "Kuzey Işıkları" "Sade Grafit")
DOSYALAR=(axs-gecesi derin-okyanus gun-batimi kuzey-isiklari sade-grafit)
{
    echo '<?xml version="1.0" encoding="UTF-8"?>'
    echo '<!DOCTYPE wallpapers SYSTEM "gnome-wp-list.dtd">'
    echo '<wallpapers>'
    for i in 0 1 2 3 4; do
        "$W/mkicon" duvar "$i" "$B/${DOSYALAR[$i]}.jpg" 2560 1440 || die "duvar kâğıdı çizilemedi: $i"
        printf '  <wallpaper deleted="false">\n    <name>AxsOS — %s</name>\n    <filename>/usr/share/backgrounds/axsos/%s.jpg</filename>\n    <options>zoom</options>\n  </wallpaper>\n' \
            "${ADLAR[$i]}" "${DOSYALAR[$i]}"
    done
    echo '</wallpapers>'
} > "$K/usr/share/cinnamon-background-properties/axsos.xml"
cp "$K/usr/share/cinnamon-background-properties/axsos.xml" "$K/usr/share/gnome-background-properties/axsos.xml"

# Cinnamon tema önizlemesi (Ayarlar > Temalar)
"$W/mkicon" duvar 0 "$W/onizleme.png" 120 80 && cp "$W/onizleme.png" "$T/cinnamon/thumbnail.png"

# 5) Plank dock teması, araç, menü kaydı, slick-greeter (giriş ekranı) örneği
install -Dm644 "$G/plank/dock.theme" "$K/usr/share/plank/themes/AxsOS/dock.theme"
install -Dm755 "$G/axsos-gorunum" "$K/usr/bin/axsos-gorunum"
install -Dm644 "$G/axsos-gorunum.desktop" "$K/usr/share/applications/axsos-gorunum.desktop"
install -Dm644 "$MT/debian/copyright" "$K/usr/share/doc/axsos-gorunum/copyright"
cat >> "$K/usr/share/doc/axsos-gorunum/copyright" <<'EOF'

AxsOS teması linuxmint/mint-themes (Mint-Y, GPL-3+) temel alınarak renkleri değiştirilmiş
bir türevdir. Simgeler ve duvar kâğıtları AxsOS'un (AxsDE) çizim kodu ile üretilmiştir.
EOF

SURUM="1.0.$(git -C "$ROOT" rev-list --count HEAD 2>/dev/null || echo 0)"
BOYUT=$(du -sk --exclude=DEBIAN "$K" | cut -f1)
cat > "$K/DEBIAN/control" <<EOF
Package: axsos-gorunum
Version: $SURUM
Architecture: all
Maintainer: Nylithra <https://github.com/Nylithra/axs-os>
Installed-Size: $BOYUT
Depends: fonts-inter, fonts-jetbrains-mono
Recommends: plank, zenity, dconf-cli
Suggests: axs
Section: x11
Priority: optional
Homepage: https://axs-project.vercel.app
Description: Linux Mint için AxsOS görünümü (tema, simgeler, panel, dock)
 Linux Mint'i (Cinnamon) AxsOS masaüstü gibi gösterir: koyu lacivert/mor AxsOS
 teması (GTK, Cinnamon, pencere kenarları), AxsOS simgeleri, 5 AxsOS duvar
 kâğıdı, üstte panel + altta dock (Plank), soldaki pencere düğmeleri ve Inter /
 JetBrains Mono yazı tipleri. Kurduktan sonra: axsos-gorunum (geri almak için:
 axsos-gorunum geri-al). Önceki ayarlar yedeklenir.
EOF
cat > "$K/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
command -v gtk-update-icon-cache >/dev/null && gtk-update-icon-cache -q -f /usr/share/icons/AxsOS || true
EOF
chmod 755 "$K/DEBIAN/postinst"
find "$K/usr" -type d -exec chmod 755 {} +

mkdir -p "$OUT"
rm -f "$OUT"/axsos-gorunum_*_all.deb
DEB="$OUT/axsos-gorunum_${SURUM}_all.deb"
dpkg-deb --root-owner-group -Zxz --build "$K" "$DEB" >/dev/null || die "dpkg-deb başarısız"
cp "$DEB" "$OUT/axsos-gorunum.deb"
log "Hazır: $DEB ($(du -h "$DEB" | cut -f1))"
