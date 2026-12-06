#!/usr/bin/env python3
"""arayuz_gtk - Axs kolay arayuz sunucusu (GTK 3; Linux Mint, Ubuntu, Debian...)

AxsOS'taki /usr/bin/arayuz ile ayni satir protokolunu konusur; boylece "use arayuz"
ile yazilan Axs programlari AxsOS disindaki Linux masaustlerinde de ayni sekilde calisir.
Pencere sistemin kendi temasiyla (Mint-Y, Adwaita...) cizilir.

stdin'e satir satir komut gelir, olaylar stdout'a yazilir. Alanlar TAB ile ayrilir;
alan icinde \\n, \\t ve \\\\ kacis dizisidir. Komutlar ve olaylar: apps/arayuz/main.c basi.
"""

import os
import sys

try:
    import gi
    gi.require_version("Gtk", "3.0")
    gi.require_version("GdkPixbuf", "2.0")
    from gi.repository import GdkPixbuf, GLib, Gtk, Pango
except (ImportError, ValueError) as e:
    sys.stderr.write("arayuz: GTK 3 bulunamadi (%s)\n"
                     "Kurmak icin: sudo apt install python3-gi gir1.2-gtk-3.0\n" % e)
    sys.exit(2)


def coz(s):
    cikti, i = [], 0
    while i < len(s):
        c = s[i]
        if c == "\\" and i + 1 < len(s):
            i += 1
            c = {"n": "\n", "t": "\t"}.get(s[i], s[i])
        cikti.append(c)
        i += 1
    return "".join(cikti)


def kac(s):
    return str(s).replace("\\", "\\\\").replace("\t", "\\t").replace("\n", "\\n")


def tamsayi(v, varsayilan=0):
    try:
        return int(float(v))
    except (TypeError, ValueError):
        return varsayilan


def bol(v):
    return [] if v == "" else v.split("|")


CSS = b"""
.axs-baslik { font-size: 150%; font-weight: bold; }
.axs-icerik { padding: 0; }
"""


class Oge:
    def __init__(self, tur, kimlik, kok, ic=None):
        self.tur = tur
        self.kimlik = kimlik
        self.kok = kok          # pencereye eklenen asil parca
        self.ic = ic or kok     # icine oge eklenen kap (satir/kutu)
        self.parcalar = []      # secenek dugmeleri / liste satirlari
        self.ogeler = []
        self.son = None         # kaydirici: son bildirilen deger


class Sunucu:
    def __init__(self):
        self.ogeler = {}
        self.sessiz = 0         # programdan yapilan degisikliklerde olay yollama
        self.pencere = None
        self.kok = None
        self.tampon = b""
        self.bitti = False

    # -- cikti ---------------------------------------------------------
    def olay(self, *alanlar):
        if self.sessiz and alanlar[0] in ("degisti", "gonder"):
            return
        try:
            sys.stdout.write("\t".join(kac(a) for a in alanlar) + "\n")
            sys.stdout.flush()
        except (BrokenPipeError, OSError):
            self.cik()

    def cik(self):
        if not self.bitti:
            self.bitti = True
            Gtk.main_quit()

    # -- pencere -------------------------------------------------------
    def ac(self, baslik, genislik, yukseklik):
        saglayici = Gtk.CssProvider()
        saglayici.load_from_data(CSS)
        Gtk.StyleContext.add_provider_for_screen(
            self.ekran(), saglayici, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION)
        p = Gtk.Window(title=baslik)
        p.set_default_size(max(200, genislik), max(120, yukseklik))
        p.set_position(Gtk.WindowPosition.CENTER)
        p.set_icon_name("axs")
        p.connect("delete-event", self.kapandi)
        kaydir = Gtk.ScrolledWindow()
        kaydir.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
        self.kok = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=12)
        self.kok.set_border_width(20)
        kaydir.add(self.kok)
        p.add(kaydir)
        p.show_all()
        self.pencere = p
        self.olay("hazir")

    @staticmethod
    def ekran():
        from gi.repository import Gdk
        return Gdk.Screen.get_default()

    def kapandi(self, *_):
        self.olay("kapandi")
        self.cik()
        return False

    # -- ogeler ----------------------------------------------------------
    def ust(self, kimlik):
        o = self.ogeler.get(kimlik)
        return o.ic if o is not None else self.kok

    def ekle(self, tur, kimlik, ust_kimlik, d):
        def al(i, v=""):
            return d[i] if i < len(d) else v

        o = None
        if tur == "baslik":
            w = Gtk.Label(label=al(0), xalign=0)
            w.set_line_wrap(True)
            w.get_style_context().add_class("axs-baslik")
            o = Oge(tur, kimlik, w)
        elif tur == "yazi":
            w = Gtk.Label(label=al(0), xalign=0)
            w.set_line_wrap(True)
            w.set_line_wrap_mode(Pango.WrapMode.WORD_CHAR)
            w.set_selectable(True)
            o = Oge(tur, kimlik, w)
        elif tur == "dugme":
            w = Gtk.Button(label=al(0))
            o = Oge(tur, kimlik, w)
            self.stil(o, al(1, "normal"))
            w.connect("clicked", lambda *_: self.olay("tik", kimlik))
        elif tur == "giris":
            w = Gtk.Entry()
            w.set_placeholder_text(al(0))
            w.set_text(al(1))
            w.set_visibility(al(2, "0") != "1")
            w.connect("changed", lambda e: self.olay("degisti", kimlik, e.get_text()))
            w.connect("activate", lambda e: self.olay("gonder", kimlik, e.get_text()))
            o = Oge(tur, kimlik, w)
        elif tur == "onay":
            w = Gtk.CheckButton(label=al(0))
            w.set_active(al(1, "0") == "1")
            w.connect("toggled", lambda b: self.olay("degisti", kimlik, "1" if b.get_active() else "0"))
            o = Oge(tur, kimlik, w)
        elif tur == "secenek":
            w = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=0)
            w.get_style_context().add_class("linked")
            o = Oge(tur, kimlik, w)
            self.secenek_kur(o, bol(al(0)), tamsayi(al(1)))
        elif tur == "liste":
            lb = Gtk.ListBox()
            lb.set_selection_mode(Gtk.SelectionMode.SINGLE)
            lb.set_activate_on_single_click(False)
            cerceve = Gtk.ScrolledWindow()
            cerceve.set_shadow_type(Gtk.ShadowType.IN)
            cerceve.set_policy(Gtk.PolicyType.NEVER, Gtk.PolicyType.AUTOMATIC)
            cerceve.set_size_request(-1, max(1, tamsayi(al(1), 6)) * 34)
            cerceve.add(lb)
            o = Oge(tur, kimlik, cerceve, lb)
            o.ic = None
            o.liste = lb
            lb.connect("row-selected", self.liste_secildi, o)
            lb.connect("row-activated", self.liste_etkin, o)
            self.liste_kur(o, bol(al(0)))
        elif tur == "ilerleme":
            w = Gtk.ProgressBar()
            w.set_fraction(max(0, min(100, tamsayi(al(0)))) / 100)
            w.set_show_text(True)
            w.set_text("%%%d" % max(0, min(100, tamsayi(al(0)))))
            o = Oge(tur, kimlik, w)
        elif tur == "kaydirici":
            en_az, en_cok = tamsayi(al(0)), tamsayi(al(1), 100)
            if en_cok <= en_az:
                en_cok = en_az + 1
            w = Gtk.Scale.new_with_range(Gtk.Orientation.HORIZONTAL, en_az, en_cok, 1)
            w.set_digits(0)
            w.set_value(tamsayi(al(2), en_az))
            o = Oge(tur, kimlik, w)
            o.son = int(w.get_value())
            w.connect("value-changed", self.kaydirici_degisti, o)
        elif tur == "ayrac":
            o = Oge(tur, kimlik, Gtk.Separator(orientation=Gtk.Orientation.HORIZONTAL))
        elif tur == "bosluk":
            w = Gtk.Box()
            w.set_size_request(-1, max(0, tamsayi(al(0), 10)))
            o = Oge(tur, kimlik, w)
        elif tur == "resim":
            w = Gtk.Image()
            o = Oge(tur, kimlik, w)
            o.yol, o.yukseklik = al(0), tamsayi(al(1))
            self.resim_yukle(o)
        elif tur == "satir":
            w = Gtk.Box(orientation=Gtk.Orientation.HORIZONTAL, spacing=8, homogeneous=True)
            o = Oge(tur, kimlik, w)
        elif tur == "kutu":
            w = Gtk.Frame(label=al(0) or None)
            ic = Gtk.Box(orientation=Gtk.Orientation.VERTICAL, spacing=10)
            ic.set_border_width(12)
            w.add(ic)
            o = Oge(tur, kimlik, w, ic)
        if o is None:
            return
        if o.ic is None:
            o.ic = self.kok
        self.ogeler[kimlik] = o
        kap = self.ust(ust_kimlik)
        if kap is self.kok or isinstance(kap, Gtk.Box) and kap.get_orientation() == Gtk.Orientation.VERTICAL:
            kap.pack_start(o.kok, False, False, 0)
        else:
            kap.pack_start(o.kok, True, True, 0)
        o.kok.show_all()

    def stil(self, o, ad):
        ctx = o.kok.get_style_context()
        for s in ("suggested-action", "destructive-action", "flat"):
            ctx.remove_class(s)
        o.kok.set_relief(Gtk.ReliefStyle.NORMAL)
        if ad in ("birincil", "primary"):
            ctx.add_class("suggested-action")
        elif ad in ("tehlike", "danger"):
            ctx.add_class("destructive-action")
        elif ad in ("sade", "ghost"):
            o.kok.set_relief(Gtk.ReliefStyle.NONE)
            ctx.add_class("flat")

    def secenek_kur(self, o, ogeler, secili):
        for b in o.parcalar:
            b.destroy()
        o.parcalar, o.ogeler, grup = [], ogeler, None
        self.sessiz += 1
        for i, ad in enumerate(ogeler):
            b = Gtk.RadioButton.new_with_label_from_widget(grup, ad)
            b.set_mode(False)       # bitisik dugme gorunumu
            grup = grup or b
            b.set_active(i == secili)
            b.connect("toggled", self.secenek_degisti, o, ad)
            o.kok.pack_start(b, True, True, 0)
            o.parcalar.append(b)
        o.kok.show_all()
        self.sessiz -= 1

    def secenek_degisti(self, b, o, ad):
        if b.get_active():
            self.olay("degisti", o.kimlik, ad)

    def liste_kur(self, o, ogeler):
        self.sessiz += 1
        for r in o.liste.get_children():
            r.destroy()
        o.ogeler = ogeler
        for ad in ogeler:
            etiket = Gtk.Label(label=ad, xalign=0)
            etiket.set_margin_start(10)
            etiket.set_margin_end(10)
            etiket.set_margin_top(7)
            etiket.set_margin_bottom(7)
            etiket.set_ellipsize(Pango.EllipsizeMode.END)
            o.liste.add(etiket)
        o.liste.show_all()
        self.sessiz -= 1

    def liste_secildi(self, lb, satir, o):
        if satir is not None and 0 <= satir.get_index() < len(o.ogeler):
            self.olay("degisti", o.kimlik, o.ogeler[satir.get_index()])

    def liste_etkin(self, lb, satir, o):
        if 0 <= satir.get_index() < len(o.ogeler):
            self.olay("gonder", o.kimlik, o.ogeler[satir.get_index()])

    def kaydirici_degisti(self, w, o):
        v = int(round(w.get_value()))
        if v != o.son:
            o.son = v
            self.olay("degisti", o.kimlik, str(v))

    def resim_yukle(self, o):
        try:
            pb = GdkPixbuf.Pixbuf.new_from_file(o.yol)
        except GLib.Error:
            o.kok.set_from_icon_name("image-missing", Gtk.IconSize.DIALOG)
            return
        g, y = pb.get_width(), pb.get_height()
        hedef_y = o.yukseklik if o.yukseklik > 0 else y
        en_cok_g = 1200
        if self.pencere is not None:
            en_cok_g = max(64, self.pencere.get_size()[0] - 40)
        olcek = min(hedef_y / y, en_cok_g / g)
        if abs(olcek - 1) > 0.01:
            pb = pb.scale_simple(max(1, int(g * olcek)), max(1, int(y * olcek)), GdkPixbuf.InterpType.BILINEAR)
        o.kok.set_from_pixbuf(pb)

    # -- ayarla ----------------------------------------------------------
    def ayarla(self, kimlik, alan, deger):
        o = self.ogeler.get(kimlik)
        if o is None:
            return
        w = o.kok
        self.sessiz += 1
        try:
            if alan == "metin":
                if o.tur in ("baslik", "yazi"):
                    w.set_label(deger)
                elif o.tur in ("dugme", "onay"):
                    w.set_label(deger)
                elif o.tur == "giris":
                    if w.get_text() != deger:
                        w.set_text(deger)
                elif o.tur == "kutu":
                    w.set_label(deger or None)
                elif o.tur == "resim":
                    o.yol = deger
                    self.resim_yukle(o)
            elif alan == "deger":
                if o.tur == "onay":
                    w.set_active(deger == "1")
                elif o.tur == "secenek":
                    i = tamsayi(deger, -1)
                    if 0 <= i < len(o.parcalar):
                        o.parcalar[i].set_active(True)
                elif o.tur == "liste":
                    i = tamsayi(deger, -1)
                    satir = o.liste.get_row_at_index(i) if i >= 0 else None
                    if satir is not None:
                        o.liste.select_row(satir)
                    else:
                        o.liste.unselect_all()
                elif o.tur == "ilerleme":
                    v = max(0, min(100, tamsayi(deger)))
                    w.set_fraction(v / 100)
                    w.set_text("%%%d" % v)
                elif o.tur == "kaydirici":
                    o.son = tamsayi(deger)
                    w.set_value(o.son)
                elif o.tur == "giris":
                    w.set_text(deger)
            elif alan == "ogeler":
                if o.tur == "secenek":
                    self.secenek_kur(o, bol(deger), -1)
                elif o.tur == "liste":
                    self.liste_kur(o, bol(deger))
            elif alan == "etkin":
                w.set_sensitive(deger == "1")
            elif alan == "gorunur":
                w.set_visible(deger == "1")
            elif alan == "stil" and o.tur == "dugme":
                self.stil(o, deger)
        finally:
            self.sessiz -= 1

    # -- komut satiri ----------------------------------------------------
    def komut(self, satir):
        a = [coz(x) for x in satir.split("\t")]
        k = a[0]
        if self.pencere is None:
            if k == "ac":
                self.ac(a[1] if len(a) > 1 else "Axs",
                        tamsayi(a[2] if len(a) > 2 else 480, 480),
                        tamsayi(a[3] if len(a) > 3 else 360, 360))
            return
        if k == "ekle" and len(a) >= 4:
            self.ekle(a[1], a[2], a[3], a[4:])
        elif k == "ayarla" and len(a) >= 4:
            self.ayarla(a[1], a[2], a[3])
        elif k == "sil" and len(a) > 1:
            o = self.ogeler.pop(a[1], None)
            if o is not None:
                o.kok.destroy()
        elif k == "temizle":
            for c in self.kok.get_children():
                c.destroy()
            self.ogeler.clear()
        elif k == "baslikyaz" and len(a) > 1:
            self.pencere.set_title(a[1])
        elif k == "boyut" and len(a) > 2:
            self.pencere.resize(max(200, tamsayi(a[1], 480)), max(120, tamsayi(a[2], 360)))
        elif k == "odak" and len(a) > 1:
            o = self.ogeler.get(a[1])
            if o is not None:
                (o.liste if o.tur == "liste" else o.kok).grab_focus()
        elif k == "kapat":
            self.olay("kapandi")
            self.cik()

    def girdi(self, kaynak, kosul):
        try:
            veri = os.read(kaynak, 65536)
        except OSError:
            veri = b""
        if not veri:
            self.cik()
            return False
        self.tampon += veri
        while b"\n" in self.tampon and not self.bitti:
            satir, self.tampon = self.tampon.split(b"\n", 1)
            satir = satir.decode("utf-8", "replace").rstrip("\r")
            if satir:
                self.komut(satir)
        return not self.bitti


def main():
    ok, _ = Gtk.init_check(sys.argv)
    if not ok:
        sys.stderr.write("arayuz: grafik ekran bulunamadi. Pencereli Axs programlarini masaustu "
                         "oturumundaki bir terminalden calistirin.\n")
        return 2
    s = Sunucu()
    GLib.io_add_watch(sys.stdin.fileno(), GLib.PRIORITY_DEFAULT,
                      GLib.IOCondition.IN | GLib.IOCondition.HUP | GLib.IOCondition.ERR, s.girdi)
    Gtk.main()
    return 0


if __name__ == "__main__":
    sys.exit(main())
