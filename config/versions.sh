# AxsOS - pinned upstream component versions
KERNEL_VERSION=6.12.111      # Linux LTS
BUSYBOX_VERSION=1.36.1       # statik, musl ile
ZLIB_VERSION=1.3.2
OPENSSL_VERSION=3.5.8        # Python ssl modülü için (Axs açılışta ssl yükler)
SQLITE_VERSION=3.53.4       # Axs connect(veri.db) için
PYTHON_VERSION=3.13.15       # Axs yorumlayıcısının çalışma zamanı
AXS_REPO=https://github.com/Nylithra/axs
AXS_REF=918fe0559287685fbfa2857df9fd2d2286ad8274  # Axs dili (commit veya dal)
# AxsDE masaüstü
STB_REF=2c980bb59875b0d32144a71867fbdebb2f77cd20   # nothings/stb (stb_truetype)
INTER_VERSION=v4.1           # rsms/inter (arayüz yazı tipi, OFL)
JBMONO_VERSION=v2.304        # JetBrains/JetBrainsMono (terminal/editör yazı tipi, OFL)
NOVNC_VERSION=v1.6.0          # tarayıcıdan masaüstü (./run.sh gui, ekran yoksa)
# Kabuk ve araçlar (shell aşaması)
BASH_VER=5.2.37              # GNU bash (varsayılan kabuk)
NCURSES_VER=6.5              # nano ve bash için terminfo
NANO_VER=8.4                 # metin düzenleyici
CURL_VER=8.18.0              # HTTPS istemcisi (axpkg uzak depo, tarayıcı indirme)
# Uzak paket deposu: CI "paketler" sürümüne INDEX + .axp dosyalarını yükler (axpkg update)
REMOTE_REPO=https://github.com/Nylithra/axs-os/releases/download/paketler
# Tarayıcı çalışma ortamı (uzak depo paketi; ./build.sh tarayici, root ister)
TARAYICI_UBUNTU=noble        # Ubuntu 24.04 LTS kütüphaneleri (glibc, GTK, X)
TARAYICI_ORTAM_VER=1.2       # tarayici-ortami paket sürümü
E2FS_VER=1.47.3              # e2fsprogs: kalıcı depolama diski için mkfs.ext4 / e2fsck

# Hazır kurulu araçlar (Ubuntu paketleri + glibc çalışma zamanı; scripts/build-araclar.sh)
ARACLAR_UBUNTU=noble
ARACLAR_PAKETLER="gcc make binutils libc6-dev vim htop iproute2 iputils-ping tar gzip bzip2 libc-bin"

# Linux Mint görünüm paketi (axsos-gorunum): AxsOS teması Mint-Y'den türetilir
MINT_THEMES_REPO=https://github.com/linuxmint/mint-themes
MINT_THEMES_REF=168c6f99aa9eaa0f7cfeca3d20bb2a1c4ec53c04
