#!/system/bin/sh
MODDIR=${0%/*}
PANEL="$MODDIR/bin/pico_hand_panel"

# Wait for Android boot completion before starting rootless companion mailbox worker
while [ "$(getprop sys.boot_completed)" != "1" ]; do
  sleep 2
done

chmod 0755 "$PANEL" 2>/dev/null || true

# Supervise the inotify-based mailbox worker (0% idle CPU; exits immediately with code 6 if already running)
while [ -x "$PANEL" ]; do
  "$PANEL"
  rc=$?
  if [ "$rc" -eq 6 ]; then
    exit 0
  fi
  sleep 3
done
