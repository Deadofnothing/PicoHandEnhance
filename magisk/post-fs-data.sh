#!/system/bin/sh
MODDIR=${0%/*}

# Ensure proper SELinux labels on overlay libraries and Quest HTA models
for lib in \
  "$MODDIR/system/lib64/libHandTracking.so" \
  "$MODDIR/system/lib64/libHandTracking_orig.so" \
  "$MODDIR/system/lib64/libopenxr_forwardloader.so" \
  "$MODDIR/system/lib/libopenxr_forwardloader.so"
do
  if [ -f "$lib" ]; then
    chmod 0644 "$lib"
    chcon u:object_r:system_lib_file:s0 "$lib" 2>/dev/null || true
  fi
done

if [ -d "$MODDIR/system/etc/pxr/handtracking/quest" ]; then
  chmod 0755 "$MODDIR/system/etc/pxr/handtracking/quest"
  chmod 0644 "$MODDIR/system/etc/pxr/handtracking/quest/"* 2>/dev/null || true
  chcon -R u:object_r:system_etc_pxr_file:s0 "$MODDIR/system/etc/pxr/handtracking/quest" 2>/dev/null || true
fi

# Ensure cache & root-private lock directories fd-relatively (no shell symlink/TOCTOU races).
if [ -f "$MODDIR/bin/pico_hand_panel" ]; then
  chmod 0755 "$MODDIR/bin/pico_hand_panel" 2>/dev/null || true
  "$MODDIR/bin/pico_hand_panel" --init-dirs
  rc=$?
  if [ "$rc" -ne 0 ]; then
    log -p e -t PicoHandPanel "post-fs-data: pico_hand_panel --init-dirs failed (rc=$rc)" 2>/dev/null || true
  fi
fi
