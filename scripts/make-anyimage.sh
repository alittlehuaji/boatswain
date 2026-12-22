#!/bin/sh
#
# Build an AnyLinux AppImage for Boatswain using quick-sharun + sharun.
#
# Usage: ./scripts/make-anyimage.sh
# Output: ./build-anyimage/dist/Boatswain-<version>-anylinux-<arch>.AppImage
#

set -eu

CONTAINER_IMAGE="ghcr.io/pkgforge-dev/archlinux:latest"
PROFILE="${PROFILE:-default}"
APPLICATION_ID="com.feaneron.Boatswain"

if [ "$PROFILE" = "development" ]; then
  APPLICATION_ID="com.feaneron.Boatswain.Devel"
fi

if [ ! -f /etc/arch-release ]; then
  echo "Error: this script must be run inside an Arch Linux container." >&2
  echo "Example:" >&2
  echo "  docker run --rm -v \"\$PWD\":/src -w /src $CONTAINER_IMAGE sh scripts/make-anyimage.sh" >&2
  exit 1
fi

echo "Installing build dependencies..."
echo "---------------------------------------------------------------"
pacman -Syu --noconfirm \
  base-devel \
  meson \
  ninja \
  gettext \
  gobject-introspection \
  glib2 \
  glib2-devel \
  gtk4 \
  libadwaita \
  libpeas-2 \
  gjs \
  libportal-gtk4 \
  glycin \
  libdex \
  graphene \
  json-glib \
  libgudev \
  hidapi \
  desktop-file-utils \
  gtk-update-icon-cache \
  appstream \
  bubblewrap \
  squashfs-tools \
  patchelf \
  wget \
  xorg-server-xvfb \
  zsync

SHARUN_URL="https://raw.githubusercontent.com/pkgforge-dev/Anylinux-AppImages/refs/heads/main/useful-tools/quick-sharun.sh"

if command -v quick-sharun >/dev/null 2>&1; then
  QS=quick-sharun
else
  wget --retry-connrefused --tries=30 "$SHARUN_URL" -O /tmp/quick-sharun
  chmod +x /tmp/quick-sharun
  QS=/tmp/quick-sharun
fi

rm -rf build-anyimage
BUILD_DIR="$PWD/build-anyimage/build"

echo "Building Boatswain..."
echo "---------------------------------------------------------------"
meson setup "$BUILD_DIR" \
  --prefix=/usr \
  --libdir=lib \
  --buildtype=release \
  -Dprofile="$PROFILE"
meson compile -C "$BUILD_DIR"
meson install -C "$BUILD_DIR"
glib-compile-schemas /usr/share/glib-2.0/schemas

VERSION=$(sed -n "s/^[[:space:]]*version:[[:space:]]*'\([^']*\)'.*/\1/p" meson.build | head -n1)
if [ -z "$VERSION" ]; then
  VERSION=$(git describe --tags --always 2>/dev/null || echo "unknown")
fi

ARCH=$(uname -m)
REPOSITORY=${GITHUB_REPOSITORY:-alittlehuaji/boatswain}

export ARCH VERSION
export APPDIR="$PWD/build-anyimage/AppDir"
export OUTPATH="$PWD/build-anyimage/dist"
export OUTNAME="Boatswain-${VERSION}-anylinux-${ARCH}.AppImage"
export UPINFO="gh-releases-zsync|${REPOSITORY%/*}|${REPOSITORY#*/}|latest|*anylinux*${ARCH}.AppImage.zsync"
export ICON="/usr/share/icons/hicolor/scalable/apps/${APPLICATION_ID}.svg"
export DESKTOP="/usr/share/applications/${APPLICATION_ID}.desktop"
export ANYLINUX_LIB=1
export USE_HOST_DRIVERS=1
export DEPLOY_GLYCIN=1
export DEPLOY_LIBPEAS=1

echo "Bundling AppImage..."
echo "---------------------------------------------------------------"
"$QS" /usr/bin/boatswain

echo "Restoring locale files..."
echo "---------------------------------------------------------------"
restore_locale_domain() {
  domain=$1
  while IFS= read -r lang; do
    case "$lang" in
      \#*|"") continue ;;
    esac
    [ -f "po/$lang.po" ] || continue
    src="/usr/share/locale/$lang/LC_MESSAGES/$domain.mo"
    [ -f "$src" ] || continue
    dst="$APPDIR/share/locale/$lang/LC_MESSAGES"
    mkdir -p "$dst"
    cp "$src" "$dst/"
  done < po/LINGUAS
}

for domain in boatswain gtk40 glib20 libadwaita libpeas-2 json-glib-1.0; do
  restore_locale_domain "$domain"
done

install -Dm644 "/usr/share/metainfo/${APPLICATION_ID}.metainfo.xml" \
  "$APPDIR/share/metainfo/${APPLICATION_ID}.metainfo.xml"

echo "Checking bundled files..."
echo "---------------------------------------------------------------"
for path in \
  "$APPDIR/lib/girepository-1.0/Bs-0.typelib" \
  "$APPDIR/lib/girepository-1.0/Peas-2.typelib" \
  "$APPDIR/lib/libpeas-2/loaders/libgjsloader.so" \
  "$APPDIR/share/glib-2.0/schemas/gschemas.compiled" \
  "$APPDIR/share/metainfo/${APPLICATION_ID}.metainfo.xml"; do
  if [ ! -e "$path" ]; then
    echo "Error: missing expected bundled file: $path" >&2
    exit 1
  fi
done

"$QS" --make-appimage

rm -rf "$APPDIR"
rm -f "$OUTPATH"/appinfo

echo ""
echo "=== AppImage created ==="
echo "Output: $OUTPATH/$OUTNAME"