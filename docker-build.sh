#!/bin/bash
set -euo pipefail
cd /work

STATUS_FILE="/work/build_status.json"
rm -f "$STATUS_FILE"

BUILD_RC=1
TEST_RC=-1
ARCH_INFO=""
NEEDED_INFO=""

finish() {
  local rc=$?
  if [ "$BUILD_RC" -eq 0 ] && [ "$rc" -ne 0 ]; then
    BUILD_RC=$rc
  fi
  cat > "$STATUS_FILE" <<EOF
{
  "exit_code": $BUILD_RC,
  "test_eq_rc": $TEST_RC,
  "arch": "$(printf '%s' "$ARCH_INFO" | tr '\n' ' ' | tr '"' "'")",
  "needed": "$(printf '%s' "$NEEDED_INFO" | tr '\n' ' ' | tr '"' "'")"
}
EOF
}
trap finish EXIT

CROSS_COMPILE="${CROSS_COMPILE:-$(ls /opt/*/bin/*-gcc 2>/dev/null | head -n1 | sed 's/gcc$//')}"
[ -n "$CROSS_COMPILE" ] || { echo "ERROR: No aarch64 cross compiler found in /opt"; exit 1; }
CC="${CROSS_COMPILE}gcc"
READELF="${CROSS_COMPILE}readelf"
SYSROOT="$($CC -print-sysroot)"
echo "Using CC=$CC"
echo "Using SYSROOT=$SYSROOT"

EXTRA_CFLAGS=""
LDFLAGS=""
if [ ! -f "$SYSROOT/usr/include/SDL2/SDL_ttf.h" ]; then
  SDL_HDR_DIR="$(dirname "$(find /opt "$SYSROOT" -name SDL_ttf.h 2>/dev/null | head -n1)")"
  if [ -n "$SDL_HDR_DIR" ] && [ "$SDL_HDR_DIR" != "." ]; then
    EXTRA_CFLAGS="$EXTRA_CFLAGS -I$SDL_HDR_DIR"
    echo "Detected extra SDL include: $SDL_HDR_DIR"
  fi
fi

# Locate or install ALSA headers (pcm_external.h / asoundlib.h)
if [ ! -f "$SYSROOT/usr/include/alsa/pcm_external.h" ]; then
  ALSA_HDR="$(find /opt "$SYSROOT" /usr/include -name pcm_external.h 2>/dev/null | head -n1 || true)"
  if [ -z "$ALSA_HDR" ] && command -v apt-get >/dev/null 2>&1; then
    echo "Installing libasound2-dev for ALSA headers..."
    apt-get update -qq && apt-get install -y -qq libasound2-dev >/dev/null
    ALSA_HDR="$(find /usr/include -name pcm_external.h 2>/dev/null | head -n1 || true)"
  fi
  if [ -n "$ALSA_HDR" ]; then
    ALSA_INC="$(dirname "$(dirname "$ALSA_HDR")")"
    if [ "$ALSA_INC" != "$SYSROOT/usr/include" ]; then
      EXTRA_CFLAGS="$EXTRA_CFLAGS -I$ALSA_INC"
      echo "Detected ALSA include: $ALSA_INC"
    fi
  else
    echo "ERROR: alsa/pcm_external.h not found!"
    exit 1
  fi
fi

make clean
make CROSS_COMPILE="$CROSS_COMPILE" SYSROOT="$SYSROOT" EXTRA_CFLAGS="$EXTRA_CFLAGS" LDFLAGS="$LDFLAGS" all
BUILD_RC=0

echo "=== Binary inspection ==="
ARCH_INFO="$(file usbaudio_ui usbaudio_daemon libasound_module_pcm_usbeq.so 2>/dev/null || true)"
echo "$ARCH_INFO"
NEEDED_INFO="$($READELF -d usbaudio_ui usbaudio_daemon libasound_module_pcm_usbeq.so 2>/dev/null | grep -E 'File:|NEEDED' || true)"
echo "$NEEDED_INFO"
echo "=== Max GLIBC symbol versions ==="
$READELF -V usbaudio_ui usbaudio_daemon libasound_module_pcm_usbeq.so 2>/dev/null | grep -E 'GLIBC_[0-9]+\.[0-9]+' | sort -u || true

echo "=== Packaging dist/UsbAudio ==="
rm -rf /work/dist/UsbAudio
mkdir -p /work/dist/UsbAudio/bin /work/dist/UsbAudio/lib /work/dist/UsbAudio/scripts
cp /work/usbaudio_ui /work/dist/UsbAudio/usbaudio_ui
cp /work/usbaudio_daemon /work/dist/UsbAudio/bin/usbaudio_daemon
cp /work/libasound_module_pcm_usbeq.so /work/dist/UsbAudio/lib/libasound_module_pcm_usbeq.so
cp /work/pkg/launch.sh /work/dist/UsbAudio/launch.sh
cp /work/pkg/config.json /work/dist/UsbAudio/config.json
cp /work/pkg/buttons.ini /work/dist/UsbAudio/buttons.ini
cp /work/pkg/icon.png /work/dist/UsbAudio/icon.png
cp /work/pkg/scripts/daemon.sh /work/dist/UsbAudio/scripts/daemon.sh
chmod +x /work/dist/UsbAudio/usbaudio_ui /work/dist/UsbAudio/bin/usbaudio_daemon \
         /work/dist/UsbAudio/lib/libasound_module_pcm_usbeq.so \
         /work/dist/UsbAudio/launch.sh /work/dist/UsbAudio/scripts/daemon.sh

if command -v gcc >/dev/null 2>&1; then
  echo "=== Building & running host test_eq ==="
  make HOST_CC=gcc test_eq
  set +e
  ./test_eq
  TEST_RC=$?
  set -e
  echo "test_eq exited with code $TEST_RC"
else
  echo "Host gcc not installed in container; skipping host test_eq"
fi

if command -v zip >/dev/null 2>&1; then
  (cd /work/dist && rm -f UsbAudio.zip && zip -qr UsbAudio.zip UsbAudio)
  echo "Created /work/dist/UsbAudio.zip"
fi

echo "=== Build finished successfully ==="
