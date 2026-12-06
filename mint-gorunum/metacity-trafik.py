#!/usr/bin/env python3
"""Mint-Y metacity-theme-3.xml: kapat/küçült/büyüt düğmelerini AxsDE gibi renkli noktalar yapar
(kırmızı/sarı/yeşil; simge yalnızca fare üstündeyken). Pencere odakta değilse gri nokta."""
import re
import sys

yol = sys.argv[1]
x = open(yol, encoding="utf-8").read()
RENK = {"close": ("#ff5f57", "#4d0b07"), "minimize": ("#febc2e", "#5c3d00"),
        "maximize": ("#28c840", "#0a4a14"), "unmaximize": ("#28c840", "#0a4a14")}
SIMGE = {"close": "close-icon.svg", "minimize": "min-icon.svg", "maximize": "max-icon.svg",
         "unmaximize": "restore-icon.svg"}
IMG = '\t<image filename="%s" colorize="%s" x="(width-object_width)/2" y="(height-object_height)/2" width="object_width" height="object_height"/>\n'
sabitler = ""
for ad, (renk, koyu) in RENK.items():
    sabitler += '<constant name="C_axs_%s" value="%s" />\n' % (ad, renk)
    sabitler += '<constant name="C_axs_%s_bas" value="shade/%s/0.82" />\n' % (ad, renk)
    sabitler += '<constant name="C_axs_%s_simge" value="%s" />\n' % (ad, koyu)
sabitler += '<constant name="C_axs_pasif" value="#3c3c56" />\n'
x = x.replace("<!-- ::: GEOMETRY ::: -->", sabitler + "\n<!-- ::: GEOMETRY ::: -->", 1)
for ad in RENK:
    govde = {
        "%s_focused" % ad: IMG % ("button-bg.svg", "C_axs_%s" % ad),
        "%s_focused_prelight" % ad: IMG % ("button-bg.svg", "C_axs_%s" % ad) + IMG % (SIMGE[ad], "C_axs_%s_simge" % ad),
        "%s_focused_pressed" % ad: IMG % ("button-bg.svg", "C_axs_%s_bas" % ad) + IMG % (SIMGE[ad], "C_axs_%s_simge" % ad),
        "%s_unfocused" % ad: IMG % ("button-bg.svg", "C_axs_pasif"),
    }
    for isim, icerik in govde.items():
        x, n = re.subn(r'(<draw_ops name="%s">)(.*?)(</draw_ops>)' % re.escape(isim),
                       lambda m: m.group(1) + "\n" + icerik + m.group(3), x, flags=re.S)
        if n != 1:
            sys.exit("metacity-trafik: %s bulunamadı" % isim)
open(yol, "w", encoding="utf-8").write(x)
