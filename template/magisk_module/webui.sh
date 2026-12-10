#!/system/bin/sh
#
# Il2CppDumper WebUI backend.
#
# This is intentionally a small allow-list, not a general shell executor. The
# WebUI calls these subcommands through the root manager's ksu.exec bridge.
#
# Config:
#   Active:  <module-dir>/config.json        (read by the module via Zygisk fd)
#   Backup:  /data/adb/zygisk_il2cppdumper/config.json
#            (persists across module updates; post-fs-data.sh / customize.sh
#             copy it back into the module directory)
#
# The module directory is the authoritative active location because the app
# process can only access it through Zygisk's module-dir fd. The backup is for
# module updates/removals.

set -u

MODDIR="${IL2CPP_MODDIR:-$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)}"
CONFIG="$MODDIR/config.json"
LEGACY="$MODDIR/target_package"
PRIMARY_CONFIG="${IL2CPP_PRIMARY_CONFIG:-/data/adb/zygisk_il2cppdumper/config.json}"

log() {
    echo "webui.sh: $*" >&2
}

usage() {
    cat >&2 <<EOF
Usage: $0 {get|set <package> [dump_path]|clear|reset|sync|list [user|all|system]|list-json [user|all|system]|force-stop <package>|path <package>}

  get              print the active target as JSON (includes dumpPath)
  set <package>    enable and set one package, keeping the current dump path
  set <package> <dump_path>
                   set one package and an optional absolute dump path
                   (empty string clears the custom path and uses the default)
  clear            disable the target (writes enabled:false)
  reset            remove config files so the compiled default applies
  sync             copy the backup config into the module directory if needed
  list [type]      list installed packages (user|all|system; default user)
  force-stop <pkg> force-stop a package
  path <package>   print the effective dump path for a package
EOF
}

valid_package() {
    pkg="$1"
    [ -n "$pkg" ] || return 1
    [ "${#pkg}" -le 255 ] || return 1
    case "$pkg" in
        .*|*.|*..*) return 1 ;;
    esac
    printf '%s' "$pkg" | grep -Eq '^[A-Za-z0-9_]+(\.[A-Za-z0-9_]+)+$'
}

valid_dump_path() {
    path="$1"
    [ -z "$path" ] && return 0
    [ "${#path}" -le 1024 ] || return 1
    case "$path" in
        /*) ;;
        *) return 1 ;;
    esac
    case "$path" in
        *'"'*) return 1 ;;
        *\\*) return 1 ;;
    esac
    case "$path" in
        *'
'*) return 1 ;;
    esac
    if printf '%s' "$path" | grep -q '[[:cntrl:]]'; then
        return 1
    fi
    case "/$path/" in
        *"/../"*) return 1 ;;
    esac
    return 0
}

# Print a canonical JSON representation of a config file. Returns 1 when the
# file is missing, not readable, or does not contain a valid package/enabled.
json_from_file() {
    file="$1"
    [ -f "$file" ] || return 1

    package=$(sed -n 's/.*"package"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$file" | head -n 1)
    dump_path=$(sed -n 's/.*"dumpPath"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$file" | head -n 1)
    enabled=$(sed -n \
        -e 's/.*"enabled"[[:space:]]*:[[:space:]]*true.*/true/p' \
        -e 's/.*"enabled"[[:space:]]*:[[:space:]]*false.*/false/p' \
        "$file" | head -n 1)
    updated=$(sed -n 's/.*"updatedAt"[[:space:]]*:[[:space:]]*\([0-9][0-9]*\).*/\1/p' "$file" | head -n 1)

    [ -n "$enabled" ] || enabled=true
    if [ "$enabled" = "true" ]; then
        valid_package "$package" || return 1
        valid_dump_path "$dump_path" || return 1
    else
        package=""
        dump_path=""
    fi

    printf '{"enabled":%s,"package":"%s","dumpPath":"%s","updatedAt":%s,"source":"file"}\n' \
        "$enabled" "$package" "$dump_path" "${updated:-0}"
}

# write_atomic <file> <mode> <content>
write_atomic() {
    file="$1"
    mode="$2"
    content="$3"
    dir=$(dirname "$file")
    base=$(basename "$file")
    tmp="$dir/.$base.tmp.$$"

    if ! mkdir -p "$dir"; then
        log "cannot create directory: $dir"
        return 1
    fi

    if ! (umask 077; printf '%s\n' "$content" > "$tmp"); then
        rm -f "$tmp"
        return 1
    fi
    chmod "$mode" "$tmp" 2>/dev/null || true
    if ! mv -f "$tmp" "$file"; then
        rm -f "$tmp"
        return 1
    fi
    return 0
}

write_config() {
    file="$1"
    enabled="$2"
    package="$3"
    dump_path="$4"
    mode="${5:-0644}"
    content="{\"version\":1,\"enabled\":$enabled,\"package\":\"$package\",\"dumpPath\":\"$dump_path\",\"updatedAt\":$(date +%s 2>/dev/null || echo 0),\"updatedBy\":\"webui\"}"
    write_atomic "$file" "$mode" "$content"
}

ensure_private_dir() {
    dir="$1"
    mkdir -p "$dir" || return 1
    chmod 0700 "$dir" 2>/dev/null || true
}

do_get() {
    if [ -f "$CONFIG" ]; then
        if json_from_file "$CONFIG"; then
            return 0
        fi
        echo '{"error":"invalid config.json"}' >&2
        return 1
    fi

    if [ -f "$LEGACY" ]; then
        package=$(tr -d '\r' < "$LEGACY" | sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//')
        if valid_package "$package"; then
            printf '{"enabled":true,"package":"%s","dumpPath":"","source":"legacy"}\n' "$package"
            return 0
        fi
        echo '{"error":"invalid target_package"}' >&2
        return 1
    fi

    printf '{"enabled":false,"package":"","dumpPath":"","source":"default"}\n'
}

do_sync() {
    # The active config in the module directory wins when it is valid: the
    # WebUI writes both copies, but the backup write can fail (read-only
    # /data/adb, full disk, ...). Clobbering a good active target with a stale
    # backup at boot would silently undo the user's choice.
    if [ -f "$CONFIG" ] && json_from_file "$CONFIG" >/dev/null 2>&1; then
        if [ -f "$PRIMARY_CONFIG" ] && ! cmp -s "$CONFIG" "$PRIMARY_CONFIG"; then
            log "warning: active config differs from backup; keeping active"
        fi
        echo "ok (active config present; backup unchanged)"
        return 0
    fi

    if [ ! -f "$PRIMARY_CONFIG" ]; then
        if [ -f "$CONFIG" ]; then
            echo "webui.sh: active config is invalid and no backup exists: $CONFIG" >&2
            return 1
        fi
        echo "ok (no backup config; nothing to sync)"
        return 0
    fi

    canonical=$(json_from_file "$PRIMARY_CONFIG") || {
        echo "webui.sh: backup config is invalid: $PRIMARY_CONFIG" >&2
        return 1
    }

    # Active is missing/invalid: restore the persistent backup (module update
    # or manual removal of the active config).
    write_atomic "$CONFIG" 0644 "$canonical" || return 1
    echo "ok (restored backup to module directory)"
}

do_set() {
    package="$1"
    valid_package "$package" || {
        echo "webui.sh: invalid package name: $package" >&2
        return 2
    }

    # With no third argument, preserve the active dump path so changing the
    # package does not silently move the dump. An explicit empty argument
    # clears the custom path and falls back to <app_data_dir>/files/dump.cs.
    if [ "$#" -ge 3 ]; then
        dump_path="$3"
    else
        dump_path=""
        if [ -f "$CONFIG" ]; then
            existing=$(json_from_file "$CONFIG" 2>/dev/null) || existing=""
            dump_path=$(printf '%s' "$existing" | sed -n 's/.*"dumpPath":"\([^"]*\)".*/\1/p')
        fi
    fi

    valid_dump_path "$dump_path" || {
        echo "webui.sh: invalid dump path: $dump_path" >&2
        return 2
    }

    # Active config first: this is what the running module reads.
    write_config "$CONFIG" true "$package" "$dump_path" 0644 || {
        echo "webui.sh: cannot write active config: $CONFIG" >&2
        return 1
    }

    # Best-effort backup for updates. If this fails the active target is still
    # correct; report it on stderr so the UI can warn without losing the save.
    if ensure_private_dir "$(dirname "$PRIMARY_CONFIG")" &&
       write_config "$PRIMARY_CONFIG" true "$package" "$dump_path" 0600; then
        :
    else
        log "warning: active config saved, but backup could not be written: $PRIMARY_CONFIG"
    fi

    json_from_file "$CONFIG"
}

do_clear() {
    write_config "$CONFIG" false "" "" 0644 || {
        echo "webui.sh: cannot write active config: $CONFIG" >&2
        return 1
    }
    if ensure_private_dir "$(dirname "$PRIMARY_CONFIG")"; then
        write_config "$PRIMARY_CONFIG" false "" "" 0600 || true
    fi
    json_from_file "$CONFIG"
}

do_reset() {
    rm -f "$CONFIG" "$LEGACY" "$PRIMARY_CONFIG"
    printf '{"enabled":false,"package":"","dumpPath":"","source":"reset"}\n'
}

list_type_filter() {
    case "${1:-user}" in
        user) printf '%s' "-3" ;;
        system) printf '%s' "-s" ;;
        all|"") printf '%s' "" ;;
        *)
            echo "webui.sh: unknown list type: $1" >&2
            return 1
            ;;
    esac
}

list_packages_raw() {
    filter="$1"
    if command -v pm >/dev/null 2>&1; then
        pm list packages $filter 2>/dev/null
    else
        cmd package list packages $filter 2>/dev/null
    fi | sed -e 's/^package://' -e '/^$/d' | sort -u
}

do_list() {
    filter="$(list_type_filter "${1:-user}")" || return 1
    list_packages_raw "$filter"
}

# Single-line JSON array: some WebView bridges keep only the last line of a
# multi-line command result, so the WebUI uses this instead of `list`.
do_list_json() {
    filter="$(list_type_filter "${1:-user}")" || return 1
    tmp="$(mktemp)" || return 1
    if ! list_packages_raw "$filter" > "$tmp"; then
        rm -f "$tmp"
        return 1
    fi

    printf '['
    first=1
    while IFS= read -r pkg; do
        [ -n "$pkg" ] || continue
        if [ "$first" -eq 1 ]; then
            printf '"%s"' "$pkg"
            first=0
        else
            printf ', "%s"' "$pkg"
        fi
    done < "$tmp"
    printf ']\n'
    rm -f "$tmp"
}

do_force_stop() {
    package="$1"
    valid_package "$package" || {
        echo "webui.sh: invalid package name: $package" >&2
        return 2
    }
    command -v am >/dev/null 2>&1 || {
        echo "webui.sh: am not found" >&2
        return 1
    }
    am force-stop "$package" || return 1
    echo "ok"
}

do_path() {
    package="$1"
    valid_package "$package" || {
        echo "webui.sh: invalid package name: $package" >&2
        return 2
    }

    custom=""
    if [ -f "$CONFIG" ]; then
        cfg=$(json_from_file "$CONFIG" 2>/dev/null) || cfg=""
        cfg_package=$(printf '%s' "$cfg" | sed -n 's/.*"package":"\([^"]*\)".*/\1/p')
        custom=$(printf '%s' "$cfg" | sed -n 's/.*"dumpPath":"\([^"]*\)".*/\1/p')
        if [ "$cfg_package" = "$package" ] && [ -n "$custom" ]; then
            case "$custom" in
                */) printf '%sdump.cs\n' "$custom" ;;
                *)
                    if [ -d "$custom" ]; then
                        printf '%s/dump.cs\n' "$custom"
                    else
                        printf '%s\n' "$custom"
                    fi
                    ;;
            esac
            return 0
        fi
    fi

    printf '/data/data/%s/files/dump.cs\n' "$package"
}

case "${1:-}" in
    get)
        [ "$#" -eq 1 ] || { usage; exit 1; }
        do_get
        ;;
    set)
        [ "$#" -ge 2 ] && [ "$#" -le 3 ] || { usage; exit 1; }
        if [ "$#" -eq 3 ]; then
            do_set "$2" "" "$3"
        else
            do_set "$2"
        fi
        ;;
    clear)
        [ "$#" -eq 1 ] || { usage; exit 1; }
        do_clear
        ;;
    reset)
        [ "$#" -eq 1 ] || { usage; exit 1; }
        do_reset
        ;;
    sync)
        [ "$#" -eq 1 ] || { usage; exit 1; }
        do_sync
        ;;
    list)
        [ "$#" -ge 1 ] && [ "$#" -le 2 ] || { usage; exit 1; }
        do_list "${2:-user}"
        ;;
    list-json)
        [ "$#" -ge 1 ] && [ "$#" -le 2 ] || { usage; exit 1; }
        do_list_json "${2:-user}"
        ;;
    force-stop)
        [ "$#" -eq 2 ] || { usage; exit 1; }
        do_force_stop "$2"
        ;;
    path)
        [ "$#" -eq 2 ] || { usage; exit 1; }
        do_path "$2"
        ;;
    *)
        usage
        exit 1
        ;;
esac