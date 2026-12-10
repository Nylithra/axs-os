#!/usr/bin/env bash
# AxsDE (Linux Mint oturumu) testi: paketi kurar, Xvfb'de gerçek oturum betiğiyle (axsde-oturum) açar;
# pencere yöneticisi, X uygulaması (xterm, zenity), bildirim köprüsü (notify-send), başlatıcı ve
# axsde-mint etkinlestir/geri-al denetlenir. Ekran görüntüleri: build/out/axsde-mint*.png
. "$(dirname "$0")/common.sh"
DEB="$OUT/axsde-mint.deb"
[ -f "$DEB" ] || die "paket yok: ./build.sh axsde-mint"
SUDO=""; [ "$(id -u)" -ne 0 ] && SUDO=sudo
# kurulum sırasında hiçbir servis (lightdm) başlamasın
printf '#!/bin/sh\nexit 101\n' | $SUDO tee /usr/sbin/policy-rc.d >/dev/null
$SUDO chmod 755 /usr/sbin/policy-rc.d
trap '$SUDO rm -f /usr/sbin/policy-rc.d; kill $(jobs -p) 2>/dev/null || true' EXIT
log "Kuruluyor: $(basename "$(ls "$OUT"/axsde-mint_*_amd64.deb)")"
$SUDO env DEBIAN_FRONTEND=noninteractive apt-get install -y -q --no-install-recommends "$DEB" \
    xvfb xterm zenity libnotify-bin xdotool imagemagick x11-utils dbus-x11 >/dev/null || die "paket kurulamadı"
for f in /usr/bin/axsde /usr/bin/axsde-oturum /usr/bin/axsde-mint /usr/share/xsessions/axsde.desktop \
         /usr/lib/axsde/axsde-baslangic /usr/lib/axsde/axsde-bildirim /usr/share/fonts/axsde/Inter.ttf /etc/pam.d/axsde; do
    [ -s "$f" ] || die "eksik: $f"
done
ldd /usr/bin/axsde | grep -q "not found" && die "eksik kütüphane: $(ldd /usr/bin/axsde | grep 'not found')"

T=$(mktemp -d)
export DISPLAY=:37 XDG_RUNTIME_DIR="$T/rt" HOME="$T/ev"
mkdir -p "$XDG_RUNTIME_DIR" "$HOME" && chmod 700 "$XDG_RUNTIME_DIR"
Xvfb :37 -screen 0 1280x800x24 >/dev/null 2>&1 &
sleep 2
cat > "$T/oturum.sh" <<'E'
#!/bin/bash
/usr/bin/axsde-oturum &
for i in $(seq 1 30); do xprop -root _NET_SUPPORTING_WM_CHECK 2>/dev/null | grep -q window && break; sleep 0.5; done
sleep 3
id=$(xprop -root _NET_SUPPORTING_WM_CHECK | awk '{print $NF}')
xprop -id "$id" _NET_WM_NAME | grep -q AxsDE && echo "TEST wm: tamam" || echo "TEST wm: YOK"
notify-send "AxsDE testi" "notify-send bildirimi AxsDE kartında"
sleep 2
import -window root "$OUT_DIR/axsde-mint-bildirim.png"
xterm -T "Deneme xterm" -e sh -c 'echo AxsDE icinde xterm; sleep 60' &
zenity --info --text="AxsDE GTK testi" >"$HOME/zenity.log" 2>&1 &
for i in $(seq 1 40); do
    n=$(xprop -root _NET_CLIENT_LIST | tr ',' '\n' | grep -c 0x)
    [ "$n" -ge 2 ] && break
    sleep 0.5
done
sleep 2
echo "TEST istemci: $n"
import -window root "$OUT_DIR/axsde-mint.png"
xdotool key super; sleep 2
import -window root "$OUT_DIR/axsde-mint-baslatici.png"
xdotool key Escape; sleep 1
pgrep -f axsde-bildirim >/dev/null && echo "TEST bildirim: tamam" || echo "TEST bildirim: YOK"
pgrep -x axsde >/dev/null && echo "TEST calisiyor: tamam" || echo "TEST calisiyor: YOK"
E
chmod +x "$T/oturum.sh"
SONUC=$(OUT_DIR="$OUT" timeout 120 dbus-run-session "$T/oturum.sh" 2>/dev/null | grep "^TEST" || true)
echo "$SONUC"
cat "$HOME/zenity.log" 2>/dev/null; grep -v '^dbus-daemon' "$HOME/.cache/axsde-oturum.log" 2>/dev/null | tail -15 || true
echo "$SONUC" | grep -q "wm: tamam" || die "AxsDE pencere yöneticisi olmadı"
echo "$SONUC" | grep -q "calisiyor: tamam" || die "AxsDE çöktü"
echo "$SONUC" | grep -q "bildirim: tamam" || die "bildirim köprüsü çalışmıyor"
[ "$(echo "$SONUC" | sed -n 's/^TEST istemci: //p')" -ge 2 ] || die "X uygulamaları yönetilmedi"

# varsayılan masaüstü yap / geri al
$SUDO axsde-mint etkinlestir
grep -q 'user-session=axsde' /etc/lightdm/lightdm.conf.d/90-axsde.conf || die "lightdm ayarı yazılmadı"
$SUDO axsde-mint geri-al
[ ! -f /etc/lightdm/lightdm.conf.d/90-axsde.conf ] || die "geri-al lightdm ayarını silmedi"
log "AxsDE (Mint oturumu) testi geçti"
