#!/usr/bin/env bash
# Axs dili + kolay arayüz ("use arayuz") için Linux Mint / Ubuntu / Debian paketi (.deb).
#   ./build.sh deb   →  build/out/axs_<sürüm>_all.deb
# AxsOS'taki ile aynı Axs (AXS_REF) ve aynı arayuz kütüphanesi; pencereleri AxsDE yerine
# GTK 3 çizer (axs-ek/arayuz_gtk.py). Sistemin python3'ü kullanılır (3.8+).
. "$(dirname "$0")/common.sh"
command -v dpkg-deb >/dev/null || die "dpkg-deb yok: ./build.sh deps"
SRC="$BUILD/axs-src"
W="$BUILD/deb"
K="$W/kok"

# Axs kaynağı (build-axs.sh ile aynı: AXS_REF'e sabit)
if [ ! -d "$SRC/.git" ] || [ "$(git -C "$SRC" rev-parse HEAD 2>/dev/null)" != "$(git -C "$SRC" rev-parse "$AXS_REF^{commit}" 2>/dev/null)" ]; then
    log "Axs dili indiriliyor ($AXS_REPO @ ${AXS_REF:0:10})..."
    rm -rf "$SRC"
    git init -q "$SRC"
    git -C "$SRC" fetch -q --depth 1 "$AXS_REPO" "$AXS_REF"
    git -C "$SRC" -c advice.detachedHead=false checkout -q FETCH_HEAD
fi

AXS_SURUM=$(sed -n 's/^SURUM *= *"\([^"]*\)".*/\1/p' "$SRC/axslang/surum.py" | head -1)
[ -n "$AXS_SURUM" ] || AXS_SURUM=1.0.0
SURUM="$AXS_SURUM+git$(git -C "$SRC" rev-parse --short=7 HEAD)-$(git -C "$ROOT" rev-list --count HEAD 2>/dev/null || echo 1)"
log "Axs .deb paketi hazırlanıyor ($SURUM)..."

rm -rf "$W" && mkdir -p "$K/DEBIAN" "$K/usr/lib/axs" "$K/usr/bin"
D="$K/usr/lib/axs"
for f in axs axslang axsweb kutuphaneler examples docs README.md LICENSE; do
    [ -e "$SRC/$f" ] && cp -a "$SRC/$f" "$D/"
done
cp "$ROOT/axs-ek/axsarayuz.py" "$ROOT/axs-ek/arayuz_gtk.py" "$D/"
mkdir -p "$D/docs" "$D/examples/arayuz"
cp "$ROOT/axs-ek/arayuz.md" "$D/docs/arayuz.md"
cp "$ROOT"/axs-ek/ornekler/*.axs "$D/examples/arayuz/"
grep -q '^DIS_KUTUPHANELER = ' "$D/axslang/lib/__init__.py" || die "Axs: DIS_KUTUPHANELER bulunamadı"
cat >> "$D/axslang/lib/__init__.py" <<'EOP'

# Kolay arayüz kütüphanesi (use arayuz): /usr/lib/axs/axsarayuz.py
DIS_KUTUPHANELER.update({"arayuz": "axsarayuz", "pencere": "axsarayuz", "gui": "axsarayuz"})
EOP
find "$D" \( -name __pycache__ -o -name '*.pyc' \) -prune -exec rm -rf {} +
find "$D" -type d -exec chmod 755 {} + && find "$D" -type f -exec chmod 644 {} +
chmod 755 "$D/axs" "$D/arayuz_gtk.py"

# /usr/bin/axs: sistemin python3'ü ile
cat > "$K/usr/bin/axs" <<'EOS'
#!/bin/sh
exec /usr/bin/python3 /usr/lib/axs/axs "$@"
EOS
chmod 755 "$K/usr/bin/axs"
install -m 755 "$ROOT/axs-ek/deb/axs-ac" "$K/usr/bin/axs-ac"

# Masaüstü: menüde Axs kabuğu, .axs dosyalarına çift tık, simge, sözdizimi renklendirme
install -Dm644 "$ROOT/axs-ek/deb/axs-kabuk.desktop" "$K/usr/share/applications/axs.desktop"
install -Dm644 "$ROOT/axs-ek/deb/axs.desktop" "$K/usr/share/applications/axs-calistir.desktop"
install -Dm644 "$ROOT/axs-ek/deb/axs-mime.xml" "$K/usr/share/mime/packages/axs.xml"
install -Dm644 "$ROOT/gorseller/axsos-logo.png" "$K/usr/share/pixmaps/axs.png"
for v in gtksourceview-3.0 gtksourceview-4 gtksourceview-5 libgedit-gtksourceview-300; do
    install -Dm644 "$ROOT/axs-ek/deb/axs.lang" "$K/usr/share/$v/language-specs/axs.lang"
done
install -Dm644 "$SRC/LICENSE" "$K/usr/share/doc/axs/copyright"

BOYUT=$(du -sk --exclude=DEBIAN "$K" | cut -f1)
cat > "$K/DEBIAN/control" <<EOC
Package: axs
Version: $SURUM
Architecture: all
Maintainer: Nylithra <https://github.com/Nylithra/axs>
Installed-Size: $BOYUT
Depends: python3 (>= 3.8)
Recommends: python3-gi, gir1.2-gtk-3.0, x-terminal-emulator
Section: interpreters
Priority: optional
Homepage: https://github.com/Nylithra/axs
Description: Axs programlama dili ve kolay arayüz kütüphanesi
 Axs, Türkçe ve İngilizce anahtar kelimelerle yazılabilen, öğrenmesi kolay bir
 programlama dilidir. "use arayuz" ile birkaç satırda pencereli (GTK) program
 yazılır. Paket: axs komutu, örnekler, belgeler, .axs dosyalarına çift tıkla
 çalıştırma ve Xed/Gedit için sözdizimi renklendirmesi.
EOC
cat > "$K/DEBIAN/postinst" <<'EOS'
#!/bin/sh
set -e
python3 -m compileall -q /usr/lib/axs/axslang /usr/lib/axs/axsweb /usr/lib/axs/axsarayuz.py >/dev/null 2>&1 || true
EOS
cat > "$K/DEBIAN/prerm" <<'EOS'
#!/bin/sh
set -e
find /usr/lib/axs -name __pycache__ -type d -prune -exec rm -rf {} + 2>/dev/null || true
EOS
chmod 755 "$K/DEBIAN/postinst" "$K/DEBIAN/prerm"

mkdir -p "$OUT"
rm -f "$OUT"/axs_*_all.deb
DEB="$OUT/axs_${SURUM}_all.deb"
dpkg-deb --root-owner-group -Zxz --build "$K" "$DEB" >/dev/null || die "dpkg-deb başarısız"
log "Hazır: $DEB ($(du -h "$DEB" | cut -f1))"
