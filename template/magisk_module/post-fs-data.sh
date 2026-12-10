#!/system/bin/sh
#
# Keep the persistent backup in sync with the active module directory.
#
# /data/adb/zygisk_il2cppdumper/config.json survives module updates. The module
# itself reads <module-dir>/config.json through Zygisk's module-dir fd, so at
# boot/install we copy the backup into place. The WebUI also writes both copies
# immediately, so this is mainly a safety net for updates.

# Derive the module directory from the script path (APatch/FolkPatch
# guidance: do not hardcode module paths). Fall back to the standard path if
# the manager executes the script without a usable $0.
MODDIR="${0%/*}"
case "$MODDIR" in
    /*) ;;
    *) MODDIR="/data/adb/modules/zygisk_il2cppdumper" ;;
esac
PRIMARY="/data/adb/zygisk_il2cppdumper/config.json"

[ -f "$PRIMARY" ] || exit 0
[ -f "$MODDIR/webui.sh" ] || exit 0

exec /system/bin/sh "$MODDIR/webui.sh" sync >/dev/null 2>&1