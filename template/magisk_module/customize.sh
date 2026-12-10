#!/system/bin/sh
#
# APatch/FolkPatch installer hook (optional on other managers). Prints the
# current setup and restores the persistent backup into the module directory.

# Derive the module directory when MODPATH is not exported (FolkPatch guidance:
# do not hardcode module paths).
MODDIR="${MODPATH:-${0%/*}}"
case "$MODDIR" in
    /*) ;;
    *) MODDIR="/data/adb/modules/zygisk_il2cppdumper" ;;
esac

ui_print "- Il2CppDumper: choose one target package at runtime."
ui_print "  WebUI: KernelSU/APatch/FolkPatch module page -> WebUI"
ui_print "  Shell: su -c 'sh $MODDIR/webui.sh set com.example.game'"
ui_print "  Status: su -c 'sh $MODDIR/webui.sh get'"

if [ -f /data/adb/zygisk_il2cppdumper/config.json ]; then
    /system/bin/sh "$MODDIR/webui.sh" sync >/dev/null 2>&1 || true
fi

chmod 0755 "$MODDIR/webui.sh" "$MODDIR/post-fs-data.sh" "$MODDIR/customize.sh" "$MODDIR/action.sh" 2>/dev/null || true
if [ -d "$MODDIR/webroot" ]; then
    find "$MODDIR/webroot" -type d -exec chmod 0755 {} \; 2>/dev/null || true
    find "$MODDIR/webroot" -type f -exec chmod 0644 {} \; 2>/dev/null || true
fi