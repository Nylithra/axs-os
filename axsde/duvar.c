/* Duvar kâğıtları: gradyan + renkli ışıklar + yıldızlar + ortada silik Axs logosu.
 * AxsDE, giriş ekranı ve host araçları (mkicon: Linux Mint görünüm paketi) kullanır. */
#include "axsde.h"

#include <math.h>

typedef struct { float x, y, r; uint32_t c; float k; } Glow;

static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7feb352d;
    x ^= x >> 15;
    x *= 0x846ca68b;
    x ^= x >> 16;
    return x;
}

void wallpaper_render(Surf *dst, int idx)
{
    uint32_t c0, c1, c2;
    Glow g[4];
    int ng = 0, stars = 0;
    uint32_t ac = T.accent;
    switch (idx) {
    default:
    case 0:
        c0 = HEX(0x0B0A1A); c1 = HEX(0x1A1240); c2 = HEX(0x0E1030);
        g[ng++] = (Glow){ .18f, .22f, .55f, ac, .55f };
        g[ng++] = (Glow){ .85f, .80f, .50f, HEX(0x2563EB), .40f };
        g[ng++] = (Glow){ .70f, .15f, .30f, HEX(0xEC4899), .22f };
        stars = 1;
        break;
    case 1:
        c0 = HEX(0x051923); c1 = HEX(0x0B3142); c2 = HEX(0x0F4C5C);
        g[ng++] = (Glow){ .80f, .25f, .55f, HEX(0x22D3EE), .35f };
        g[ng++] = (Glow){ .15f, .85f, .60f, HEX(0x0EA5E9), .30f };
        break;
    case 2:
        c0 = HEX(0x120C2B); c1 = HEX(0x3B1E54); c2 = HEX(0x9B3D5A);
        g[ng++] = (Glow){ .50f, 1.05f, .65f, HEX(0xFB923C), .60f };
        g[ng++] = (Glow){ .15f, .20f, .40f, HEX(0x7C3AED), .30f };
        stars = 1;
        break;
    case 3:
        c0 = HEX(0x030B14); c1 = HEX(0x06202A); c2 = HEX(0x071A24);
        g[ng++] = (Glow){ .30f, .30f, .45f, HEX(0x10B981), .45f };
        g[ng++] = (Glow){ .65f, .20f, .40f, HEX(0x22D3EE), .35f };
        g[ng++] = (Glow){ .80f, .45f, .30f, HEX(0xA855F7), .25f };
        stars = 1;
        break;
    case 4:
        c0 = HEX(0x1C1C24); c1 = HEX(0x22222C); c2 = HEX(0x15151B);
        g[ng++] = (Glow){ .50f, .45f, .70f, ac, .10f };
        break;
    }
    float W = (float)dst->w, H = (float)dst->h;
    float asp = W / H;
    for (int y = 0; y < dst->h; y++) {
        uint32_t *row = &dst->px[y * dst->stride];
        float fy = y / H;
        for (int x = 0; x < dst->w; x++) {
            float fx = x / W;
            float t = fx * 0.35f + fy * 0.65f;
            uint32_t c = t < 0.5f ? mix(c0, c1, (int)(t * 2 * 255)) : mix(c1, c2, (int)((t - .5f) * 2 * 255));
            for (int i = 0; i < ng; i++) {
                float dx = (fx - g[i].x) * asp, dy = fy - g[i].y;
                float d2 = (dx * dx + dy * dy) / (g[i].r * g[i].r);
                if (d2 < 1) {
                    float k = (1 - d2);
                    k = k * k * g[i].k;
                    c = mix(c, g[i].c, (int)(k * 255));
                }
            }
            /* renk bantlanmasını önlemek için hafif gürültü */
            uint32_t h = hash32((uint32_t)(y * 7919 + x));
            int n = (int)(h & 3) - 1;
            int r = clampi((int)((c >> 16) & 255) + n, 0, 255);
            int gg = clampi((int)((c >> 8) & 255) + n, 0, 255);
            int b = clampi((int)(c & 255) + n, 0, 255);
            if (stars && (h >> 8) % 2400 == 0) {
                int a = 80 + (int)((h >> 20) & 127);
                r = r + (255 - r) * a / 255;
                gg = gg + (255 - gg) * a / 255;
                b = b + (255 - b) * a / 255;
            }
            row[x] = RGB(r, gg, b);
        }
    }
    /* ortada büyük, silik Axs logosu */
    surf_noclip(dst);
    draw_logo(dst, W / 2, H / 2 - H * 0.02f, fminf(W, H) * 0.34f, ALPHA(HEX(0xFFFFFF), 14), ALPHA(HEX(0xFFFFFF), 4));
}
