#!/usr/bin/env bash
# Axs .deb paketi testi (Ubuntu 24.04 = Linux Mint 22 tabanı): kurar, axs'i ve
# "use arayuz" ile GTK penceresini sanal ekranda (Xvfb) dener.
. "$(dirname "$0")/common.sh"
DEB=$(ls "$OUT"/axs_*_all.deb 2>/dev/null | head -1)
[ -n "$DEB" ] || die "paket yok: ./build.sh deb"
log "Kuruluyor: $(basename "$DEB")"
sudo apt-get install -y -q "$DEB" xvfb xauth >/dev/null || die "paket kurulamadı"
cikti=$(axs -e 'print: merhaba mint') || die "axs çalışmadı"
[ "$cikti" = "merhaba mint" ] || die "axs çıktısı beklenmedik: $cikti"
log "tamam: $(axs --surum 2>/dev/null | sed -n 1p)"
T=$(mktemp -d)
cat > "$T/pencere.axs" <<'AXS'
use arayuz
p = arayuz.pencere("Deneme", 320, 200)
y = p.yazi("0")
g = p.giris("ad", "Axs")
func kapanis()
  y.ayarla("bitti")
  ad = g.deger()
  print: pencere-tamam ad;
  p.kapat()
end
p.sonra(1, kapanis)
p.calistir()
AXS
cikti=$(cd "$T" && timeout 60 xvfb-run -a axs pencere.axs 2>&1) || die "pencereli program çalışmadı: $cikti"
echo "$cikti" | grep -q "pencere-tamam Axs" || die "arayuz (GTK) beklenen çıktıyı vermedi: $cikti"
log "tamam: use arayuz (GTK) penceresi açıldı ve kapandı"
rm -rf "$T"
cp "$DEB" "$OUT/axs-linux.deb"
log "Axs .deb testi geçti"
