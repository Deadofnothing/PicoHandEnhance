# PicoHandEnhance Magisk installer hook (runs inside Magisk installer shell).

# 1. Verify that user-prepared Quest 2 v2.10.0 runtime assets have been injected
#    into the module archive before flashing (base release archives intentionally
#    exclude proprietary Meta/PICO binaries).
ASSET_DIR="$MODPATH/system/etc/pxr/handtracking/quest"
MISSING_ASSETS=""
for f in detv62_hta.qhta dpe30_image_encoder.qhta dpe30_fusion.qhta quest_dpe30_cpu.qbin; do
  if [ ! -s "$ASSET_DIR/$f" ]; then
    MISSING_ASSETS="$MISSING_ASSETS $f"
  fi
done
if [ -n "$MISSING_ASSETS" ]; then
  ui_print "!"
  ui_print "! Missing prepared runtime assets:$MISSING_ASSETS"
  ui_print "! Run scripts/prepare_assets.py on your PC to extract and inject"
  ui_print "! Quest 2 v2.10.0 assets into this base ZIP before flashing."
  ui_print "!"
  abort "Incomplete PicoHandEnhance base module"
fi

# 2. Preserve stock PICO libHandTracking.so from the device itself as
#    libHandTracking_orig.so so hot-switching to Stock works without redistributing
#    any PICO binary.
ORIG_DST="$MODPATH/system/lib64/libHandTracking_orig.so"
is_stock_ht_lib() {
  [ -f "$1" ] || return 1
  if grep -q "persist.pxr.quest_hand.enable" "$1" 2>/dev/null; then
    return 1
  fi
  return 0
}

if ! is_stock_ht_lib "$ORIG_DST"; then
  rm -f "$ORIG_DST"
  for cand in \
    /sbin/.magisk/mirror/system/lib64/libHandTracking.so \
    /debug_ramdisk/.magisk/mirror/system/lib64/libHandTracking.so \
    /data/adb/modules/pico_hand_enhance/system/lib64/libHandTracking_orig.so \
    /data/adb/modules/quest_handtracking_pico4pro/system/lib64/libHandTracking_orig.so \
    /system/lib64/libHandTracking.so
  do
    if is_stock_ht_lib "$cand"; then
      cp -f "$cand" "$ORIG_DST"
      ui_print "- Backed up stock libHandTracking.so from $cand"
      break
    fi
  done
fi

if [ -f "$ORIG_DST" ]; then
  set_perm "$ORIG_DST" 0 0 0644
else
  ui_print "! Warning: could not locate stock libHandTracking.so for hot-switch fallback."
  ui_print "! Quest backend will still operate normally."
fi

# 3. Disable legacy pre-rename module ID if present to avoid mount conflicts.
LEGACY_MOD="/data/adb/modules/quest_handtracking_pico4pro"
if [ -d "$LEGACY_MOD" ] && [ ! -f "$LEGACY_MOD/disable" ]; then
  touch "$LEGACY_MOD/disable"
  ui_print "- Disabled legacy module quest_handtracking_pico4pro"
fi

# 4. Preserve executable permission on module-local helper BEFORE post-fs-data.sh runs
#    on first boot (Magisk's default permission pass normalizes non-system/bin files to 0644).
set_perm "$MODPATH/bin/pico_hand_panel" 0 0 0755
