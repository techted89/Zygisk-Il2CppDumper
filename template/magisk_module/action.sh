#!/system/bin/sh
#
# Optional Action button handler. The WebUI is the primary interface; this is
# a fallback for managers that expose an Action button but no WebUI.

MODDIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)

case "${1:-status}" in
    status)
        exec /system/bin/sh "$MODDIR/webui.sh" get
        ;;
    set)
        shift
        if [ "$#" -ne 1 ]; then
            echo "Usage: action.sh set <package>" >&2
            exit 1
        fi
        exec /system/bin/sh "$MODDIR/webui.sh" set "$1"
        ;;
    clear)
        exec /system/bin/sh "$MODDIR/webui.sh" clear
        ;;
    sync)
        exec /system/bin/sh "$MODDIR/webui.sh" sync
        ;;
    *)
        echo "Usage: action.sh [status|set <package>|clear|sync]" >&2
        exit 1
        ;;
esac