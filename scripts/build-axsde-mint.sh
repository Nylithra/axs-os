#!/usr/bin/env bash
# Linux Mint için AxsDE masaüstü oturumu:  ./build.sh axsde-mint  →  build/out/axsde-mint_<sürüm>_amd64.deb
#   AxsDE, X11 pencere yöneticisi + birleştirici olarak derlenir (-DAXSDE_X11, axsde/x11.c);
#   Mint'in bütün uygulamaları AxsDE pencerelerinde açılır. Giriş ekranında "AxsDE" oturumu,
#   "sudo axsde-mint etkinlestir" ile varsayılan masaüstü olur (Cinnamon gizlenir; geri-al ile döner).
# Gerekenler: ./build.sh axsde (stb + yazı tipleri) ve X geliştirme paketleri (aşağıda; eksikse söyler).
# AXSDE_MINT_DOCKER=ubuntu:22.04 → Docker içinde derler (Mint 21 ve 22'de çalışan ikili; CI böyle yapar).
. "$(dirname "$0")/common.sh"
STB="$BUILD/stb"
FONTS="$BUILD/fonts"
[ -f "$STB/stb_truetype.h" ] && [ -f "$FONTS/Inter.ttf" ] || die "stb/yazı tipleri yok, önce: ./build.sh axsde"
SURUM="${AXSDE_MINT_SURUM:-1.0.$(git -C "$ROOT" rev-list --count HEAD 2>/dev/null || echo 0)}"
PAKETLER="gcc pkg-config dpkg-dev libxcb1-dev libxcb-composite0-dev libxcb-damage0-dev libxcb-shm0-dev
 libxcb-xfixes0-dev libxcb-shape0-dev libxcb-icccm4-dev libxcb-cursor-dev librsvg2-dev libpam0g-dev libcrypt-dev"

if [ -n "${AXSDE_MINT_DOCKER:-}" ] && [ -z "${AXSDE_MINT_ICERDE:-}" ]; then
    command -v docker >/dev/null || die "docker yok"
    log "AxsDE (Mint) $AXSDE_MINT_DOCKER içinde derleniyor..."
    docker run --rm -e DEBIAN_FRONTEND=noninteractive -e AXSDE_MINT_ICERDE=1 -e AXSDE_MINT_SURUM="$SURUM" \
        -e AXSOS_BUILD="$BUILD" -e HOST_UID="$(id -u):$(id -g)" \
        -v "$ROOT:$ROOT" -v "$BUILD:$BUILD" -w "$ROOT" "$AXSDE_MINT_DOCKER" bash -c "
            apt-get update -qq && apt-get install -y -qq --no-install-recommends $(echo $PAKETLER) >/dev/null &&
            bash scripts/build-axsde-mint.sh && chown -R \$HOST_UID '$BUILD/axsde-mint' '$BUILD/out'" \
        || die "Docker içinde derleme başarısız"
    exit 0
fi

LIBS="xcb xcb-composite xcb-damage xcb-shm xcb-xfixes xcb-shape xcb-icccm xcb-cursor librsvg-2.0"
pkg-config --exists $LIBS 2>/dev/null && [ -f /usr/include/security/pam_appl.h ] ||
    die "X geliştirme paketleri eksik: sudo apt-get install -y $(echo $PAKETLER)"

W="$BUILD/axsde-mint"
K="$W/kok"
rm -rf "$W" && mkdir -p "$K/DEBIAN" "$K/usr/bin" "$K/usr/lib/axsde" "$K/usr/share/fonts/axsde" \
    "$K/usr/share/xsessions" "$K/etc/pam.d" "$K/usr/share/doc/axsde-mint"

log "AxsDE (X11 pencere yöneticisi) derleniyor..."
gcc -O2 -std=gnu11 -DAXSDE_X11 -Wall -Wextra -Werror -Wno-format-truncation \
    -I "$ROOT/axsde" -isystem "$STB" $(pkg-config --cflags librsvg-2.0) \
    -o "$K/usr/bin/axsde" "$ROOT"/axsde/*.c \
    -lm $(pkg-config --libs $LIBS) -lpam -lcrypt || die "axsde derlenemedi"
strip "$K/usr/bin/axsde"
cp "$FONTS"/*.ttf "$K/usr/share/fonts/axsde/"
M="$ROOT/mint-axsde"
install -m 755 "$M/axsde-oturum" "$M/axsde-mint" "$K/usr/bin/"
install -m 755 "$M/axsde-baslangic" "$M/axsde-bildirim" "$K/usr/lib/axsde/"
install -m 644 "$M/axsde.desktop" "$K/usr/share/xsessions/axsde.desktop"
install -m 644 "$M/pam-axsde" "$K/etc/pam.d/axsde"
cat > "$K/usr/share/doc/axsde-mint/copyright" <<'E'
AxsDE - AxsOS masaüstü ortamı (https://github.com/Nylithra/axs-os)
Yazı tipleri: Inter (SIL OFL 1.1), JetBrains Mono (SIL OFL 1.1). stb (kamu malı / MIT).
E

# bağımlılıklar: ikilinin kullandığı kütüphanelerden
cd "$W"
mkdir -p debian && echo "Source: axsde-mint" > debian/control
DEPS=$(dpkg-shlibdeps -O "$K/usr/bin/axsde" 2>/dev/null | sed -n 's/^shlibs:Depends=//p')
rm -rf debian
cd "$ROOT"
[ -n "$DEPS" ] || die "dpkg-shlibdeps bağımlılık bulamadı"
BOYUT=$(du -sk --exclude=DEBIAN "$K" | cut -f1)
cat > "$K/DEBIAN/control" <<E
Package: axsde-mint
Version: $SURUM
Architecture: amd64
Maintainer: Nylithra <https://github.com/Nylithra/axs-os>
Installed-Size: $BOYUT
Depends: $DEPS, python3, python3-gi, xclip, x11-xserver-utils, libglib2.0-bin, lightdm | gdm3 | sddm
Recommends: policykit-1-gnome | mate-polkit | lxpolkit, xdg-user-dirs, xdg-utils, cinnamon-control-center | network-manager-gnome
Suggests: axs, axsos-gorunum
Section: x11
Priority: optional
Homepage: https://axs-project.vercel.app
Description: AxsDE masaüstü ortamı (Linux Mint için)
 AxsOS'un masaüstü ortamı AxsDE'yi Linux Mint'te tam bir oturum olarak çalıştırır:
 üst çubuk, dock, başlatıcı (Super), masaüstü simgeleri, bildirimler, kilit ekranı
 (Super+L) ve AxsDE'nin kendi uygulamaları (Terminal, Dosyalar, Axs Stüdyo...).
 AxsDE pencere yöneticisi ve birleştirici olarak çalışır; Firefox, LibreOffice,
 Nemo ve diğer bütün Mint uygulamaları AxsDE pencerelerinde açılır.
 .
 Varsayılan masaüstü yapmak için: sudo axsde-mint etkinlestir
 Cinnamon'a geri dönmek için:     sudo axsde-mint geri-al
E
cat > "$K/DEBIAN/postinst" <<'E'
#!/bin/sh
set -e
command -v fc-cache >/dev/null && fc-cache -f /usr/share/fonts/axsde >/dev/null 2>&1 || true
if [ "$1" = configure ] && [ -z "$2" ]; then
    echo "AxsDE kuruldu. Giriş ekranında oturum olarak \"AxsDE\"yi seçin ya da varsayılan yapın:"
    echo "    sudo axsde-mint etkinlestir"
fi
E
cat > "$K/DEBIAN/prerm" <<'E'
#!/bin/sh
set -e
# kaldırılırken Cinnamon'u geri getir (yoksa giriş ekranında masaüstü kalmaz)
if [ "$1" = remove ] && [ -x /usr/bin/axsde-mint ]; then
    /usr/bin/axsde-mint geri-al >/dev/null 2>&1 || true
fi
E
chmod 755 "$K/DEBIAN/postinst" "$K/DEBIAN/prerm"
echo /etc/pam.d/axsde > "$K/DEBIAN/conffiles"
find "$K" -type d -exec chmod 755 {} +

mkdir -p "$OUT"
rm -f "$OUT"/axsde-mint_*_amd64.deb
DEB="$OUT/axsde-mint_${SURUM}_amd64.deb"
dpkg-deb --root-owner-group -Zxz --build "$K" "$DEB" >/dev/null || die "dpkg-deb başarısız"
cp "$DEB" "$OUT/axsde-mint.deb"
log "Hazır: $DEB ($(du -h "$DEB" | cut -f1)); bağımlılıklar: $DEPS"
