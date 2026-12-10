#!/bin/sh
# Host-side tests for template/magisk_module/webui.sh.
# Run: sh tests/test_webui.sh

set -u

ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
SCRIPT="$ROOT/template/magisk_module/webui.sh"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/il2cpp-webui-test.XXXXXX") || exit 1

MODDIR="$TMP/module"
PRIMARY="$TMP/backup/config.json"
BIN="$TMP/bin"
AM_LOG="$TMP/am.log"
mkdir -p "$MODDIR" "$BIN"

cp "$SCRIPT" "$MODDIR/webui.sh"
chmod +x "$MODDIR/webui.sh"

export IL2CPP_MODDIR="$MODDIR"
export IL2CPP_PRIMARY_CONFIG="$PRIMARY"
export PATH="$BIN:$PATH"
export AM_LOG

cat > "$BIN/pm" <<'EOF'
#!/bin/sh
if [ "$1" != "list" ] || [ "$2" != "packages" ]; then
    exit 1
fi
case "${3:-}" in
    -3) printf 'package:com.foo\npackage:com.bar\n' ;;
    -s) printf 'package:com.system.app\n' ;;
    "") printf 'package:com.foo\npackage:com.bar\npackage:com.system.app\n' ;;
    *) exit 1 ;;
esac
EOF
chmod +x "$BIN/pm"

cat > "$BIN/am" <<'EOF'
#!/bin/sh
printf '%s\n' "$*" >> "$AM_LOG"
exit 0
EOF
chmod +x "$BIN/am"

: > "$AM_LOG"

checks=0
failures=0

ok() {
    checks=$((checks + 1))
    printf 'ok %d - %s\n' "$checks" "$1"
}

fail() {
    failures=$((failures + 1))
    printf 'not ok %d - %s\n' "$checks" "$1"
}

check_eq() {
    if [ "$2" = "$3" ]; then
        ok "$1"
    else
        fail "$1 (expected [$3], got [$2])"
    fi
}

check_contains() {
    case "$2" in
        *"$3"*) ok "$1" ;;
        *) fail "$1 (expected to contain [$3], got [$2])" ;;
    esac
}

check_not_contains() {
    case "$2" in
        *"$3"*) fail "$1 (unexpected [$3])" ;;
        *) ok "$1" ;;
    esac
}

run_script() {
    OUT=$(sh "$MODDIR/webui.sh" "$@" 2>"$TMP/stderr")
    STATUS=$?
    ERR=$(cat "$TMP/stderr")
}

cleanup() {
    rm -rf "$TMP"
}
trap cleanup EXIT HUP INT TERM

# --- initial state: no config -> compiled default -------------------------
run_script get
check_eq "get with no config exits 0" "$STATUS" "0"
check_contains "get reports default source" "$OUT" '"source":"default"'
check_contains "get reports disabled with no config" "$OUT" '"enabled":false'

# --- set/get/clear/reset and permissions ----------------------------------
run_script set com.example.game
check_eq "set valid package exits 0" "$STATUS" "0"
check_contains "set writes package" "$OUT" '"package":"com.example.game"'
check_contains "set enables target" "$OUT" '"enabled":true'
check_eq "set creates active config" "$([ -f "$MODDIR/config.json" ]; echo $?)" "0"
check_eq "set creates backup config" "$([ -f "$PRIMARY" ]; echo $?)" "0"
check_eq "active config mode is 0644" "$(stat -c '%a' "$MODDIR/config.json" 2>/dev/null)" "644"
check_eq "backup config mode is 0600" "$(stat -c '%a' "$PRIMARY" 2>/dev/null)" "600"
check_eq "backup dir mode is 0700" "$(stat -c '%a' "$(dirname "$PRIMARY")" 2>/dev/null)" "700"
check_not_contains "no temp files left behind" "$(ls -a "$MODDIR")" ".tmp."

run_script get
check_eq "get after set exits 0" "$STATUS" "0"
check_contains "get returns saved package" "$OUT" '"package":"com.example.game"'

# --- custom dump path ---------------------------------------------------
run_script set com.example.game /sdcard/Download/il2cpp/dump.cs
check_eq "set with custom dump path exits 0" "$STATUS" "0"
check_contains "set writes custom dump path" "$OUT" '"dumpPath":"/sdcard/Download/il2cpp/dump.cs"'
run_script get
check_contains "get returns custom dump path" "$OUT" '"dumpPath":"/sdcard/Download/il2cpp/dump.cs"'
run_script path com.example.game
check_eq "path prints custom file" "$OUT" "/sdcard/Download/il2cpp/dump.cs"

run_script set com.example.game '/sdcard/My Games/dump.cs'
check_contains "set preserves spaces in dump path" "$OUT" '"dumpPath":"/sdcard/My Games/dump.cs"'
run_script path com.example.game
check_eq "path prints spaced custom file" "$OUT" "/sdcard/My Games/dump.cs"

run_script set com.example.game
check_contains "set without path preserves custom dump path" "$OUT" '"dumpPath":"/sdcard/My Games/dump.cs"'

run_script set com.example.game /sdcard/Download/
check_contains "set accepts trailing-slash directory" "$OUT" '"dumpPath":"/sdcard/Download/"'
run_script path com.example.game
check_eq "path appends dump.cs to trailing-slash directory" "$OUT" "/sdcard/Download/dump.cs"

mkdir -p "$TMP/existing dir"
run_script set com.example.game "$TMP/existing dir"
run_script path com.example.game
check_eq "path appends dump.cs to existing directory" "$OUT" "$TMP/existing dir/dump.cs"

run_script set com.example.game ''
check_contains "set with empty path clears custom dump path" "$OUT" '"dumpPath":""'
run_script path com.example.game
check_eq "path falls back to default after clear" "$OUT" "/data/data/com.example.game/files/dump.cs"

run_script set com.example.game "/sdcard/My Games/dump.cs"
run_script path com.foo
check_eq "path defaults for a non-target package" "$OUT" "/data/data/com.foo/files/dump.cs"

i=0
for bad in \
    'relative/path' \
    '/sdcard/../etc/passwd' \
    '/sdcard/a"b' \
    '/sdcard/a\b' \
    "/$(printf 'a%.0s' $(seq 1 1024))"; do
    i=$((i + 1))
    run_script set com.example.game "$bad"
    check_eq "rejects invalid dump path #$i" "$STATUS" "2"
    run_script get
    check_contains "invalid dump path keeps previous custom path" "$OUT" '"dumpPath":"/sdcard/My Games/dump.cs"'
done

newline_path=$(printf '/sdcard/a\012b')
run_script set com.example.game "$newline_path"
check_eq "rejects newline in dump path" "$STATUS" "2"
run_script get
check_contains "newline dump path keeps previous custom path" "$OUT" '"dumpPath":"/sdcard/My Games/dump.cs"'

run_script set com.example.game "/sdcard/My Games/dump.cs"

# --- invalid input is rejected without touching the active config ----------
cat > "$TMP/bad-packages" <<EOF
com.foo; touch $TMP/pwn
com/foo
com..foo
com.foo.
.com.foo
-com.foo
com foo
$(printf 'a%.0s' $(seq 1 200)).$(printf 'b%.0s' $(seq 1 200))
EOF

i=0
while IFS= read -r bad; do
    [ -n "$bad" ] || continue
    i=$((i + 1))
    run_script set "$bad"
    check_eq "rejects invalid package #$i (status 2)" "$STATUS" "2"
    run_script get
    check_contains "invalid set keeps previous package #$i" "$OUT" '"package":"com.example.game"'
done < "$TMP/bad-packages"

if [ -e "$TMP/pwn" ]; then
    fail "shell injection did not execute"
else
    ok "shell injection did not execute"
fi

run_script get
check_contains "invalid package keeps custom dump path" "$OUT" '"dumpPath":"/sdcard/My Games/dump.cs"'

run_script clear
check_eq "clear exits 0" "$STATUS" "0"
check_contains "clear reports disabled" "$OUT" '"enabled":false'
check_contains "clear omits package" "$OUT" '"package":""'
check_contains "clear writes backup disabled" "$(cat "$PRIMARY" 2>/dev/null)" '"enabled":false'

printf '{"enabled":false,"package":"","dumpPath":"/sdcard/x"}' > "$MODDIR/config.json"
run_script get
check_eq "get handles disabled config with custom path" "$STATUS" "0"
check_contains "get clears dump path when disabled" "$OUT" '"dumpPath":""'

run_script set com.example.game
check_eq "re-set after clear exits 0" "$STATUS" "0"

# --- sync ----------------------------------------------------------------
# A valid active config wins over the (possibly stale) backup, so a failed
# backup write at set time is not undone at the next boot.
cat > "$PRIMARY" <<EOF
{"version":1,"enabled":true,"package":"com.backup.game","updatedAt":1700000000,"updatedBy":"test"}
EOF
chmod 0600 "$PRIMARY"
run_script sync
check_eq "sync exits 0" "$STATUS" "0"
check_contains "sync keeps valid active over stale backup" "$(cat "$MODDIR/config.json")" 'com.example.game'
check_contains "sync leaves backup untouched" "$(cat "$PRIMARY")" 'com.backup.game'

pkg_of() {
    sed -n 's/.*"package"[[:space:]]*:[[:space:]]*"\([^"]*\)".*/\1/p' "$1" | head -n 1
}

# Module update removes the active config but keeps the backup: restore it.
rm -f "$MODDIR/config.json"
run_script sync
check_eq "sync restores backup after active removal" "$STATUS" "0"
check_contains "sync restored backup package" "$(cat "$MODDIR/config.json")" 'com.backup.game'
check_eq "sync restored package matches backup" "$(pkg_of "$MODDIR/config.json")" "com.backup.game"

run_script get
check_contains "get shows restored package" "$OUT" '"package":"com.backup.game"'

# An explicit disable in the active config is never undone by the backup.
printf '{"enabled":false,"package":""}' > "$MODDIR/config.json"
printf '{"enabled":true,"package":"com.backup.game"}' > "$PRIMARY"
chmod 0600 "$PRIMARY"
run_script sync
check_eq "sync keeps explicit disable" "$STATUS" "0"
check_contains "sync does not re-enable from backup" "$(cat "$MODDIR/config.json")" '"enabled":false'

run_script set com.example.game /sdcard/Sync/dump.cs
run_script sync
check_contains "sync keeps custom dump path in active" "$(cat "$MODDIR/config.json")" '"dumpPath":"/sdcard/Sync/dump.cs"'
check_contains "sync keeps custom dump path in backup" "$(cat "$PRIMARY")" '"dumpPath":"/sdcard/Sync/dump.cs"'

# reset removes all overrides, including a legacy target
run_script reset
check_eq "reset exits 0" "$STATUS" "0"
check_eq "reset removes active config" "$([ -e "$MODDIR/config.json" ]; echo $?)" "1"
check_eq "reset removes backup config" "$([ -e "$PRIMARY" ]; echo $?)" "1"
run_script get
check_contains "get after reset reports default" "$OUT" '"source":"default"'

# --- package listing ------------------------------------------------------
run_script set com.example.game
run_script list user
check_eq "list user exits 0" "$STATUS" "0"
check_contains "list user includes third-party app" "$OUT" "com.foo"
check_contains "list user includes second app" "$OUT" "com.bar"
check_not_contains "list user excludes system app" "$OUT" "com.system.app"

run_script list all
check_contains "list all includes system app" "$OUT" "com.system.app"

run_script list system
check_contains "list system includes system app" "$OUT" "com.system.app"
check_not_contains "list system excludes user app" "$OUT" "com.foo"

run_script list badtype
check_eq "list rejects unknown type" "$STATUS" "1"

# list-json emits a single-line array (bridges may drop all but the last line)
run_script list-json user
check_eq "list-json exits 0" "$STATUS" "0"
check_contains "list-json emits JSON array" "$OUT" '["com.bar", "com.foo"]'

run_script list-json all
check_contains "list-json all includes system app" "$OUT" "com.system.app"

run_script list-json badtype
check_eq "list-json rejects unknown type" "$STATUS" "1"

# --- force-stop and path --------------------------------------------------
run_script force-stop com.foo
check_eq "force-stop exits 0" "$STATUS" "0"
check_contains "force-stop calls am" "$(cat "$AM_LOG")" "force-stop com.foo"

BEFORE=$(cat "$AM_LOG")
run_script force-stop 'com.foo; touch '"$TMP"'/pwn2'
check_eq "force-stop rejects injection" "$STATUS" "2"
check_contains "force-stop rejection leaves am log unchanged" "$(cat "$AM_LOG")" "$BEFORE"

if [ -e "$TMP/pwn2" ]; then
    fail "force-stop injection did not execute"
else
    ok "force-stop injection did not execute"
fi

run_script path com.foo
check_eq "path exits 0" "$STATUS" "0"
check_eq "path prints dump path" "$OUT" "/data/data/com.foo/files/dump.cs"

run_script path 'com/foo'
check_eq "path rejects invalid package" "$STATUS" "2"

# --- errors and usage -----------------------------------------------------
run_script
check_eq "no args exits 1" "$STATUS" "1"
check_contains "no args prints usage" "$ERR" "Usage:"

run_script set
check_eq "set without package exits 1" "$STATUS" "1"
check_contains "set without package prints usage" "$ERR" "Usage:"

run_script get extra
check_eq "get with extra args exits 1" "$STATUS" "1"

printf '{"enabled":true}' > "$MODDIR/config.json"
run_script get
check_eq "get rejects config without package" "$STATUS" "1"
check_contains "get reports invalid config" "$ERR" "invalid config.json"

printf '{"enabled":false,"package":""}' > "$MODDIR/config.json"
run_script get
check_eq "get handles disabled empty package" "$STATUS" "0"
check_contains "get handles disabled empty package payload" "$OUT" '"enabled":false'

# A valid active config wins even when the backup is garbage: never clobber
# a good target with unparsable data.
printf '{"enabled":true,"package":"com.local.game"}' > "$MODDIR/config.json"
printf '{not json' > "$PRIMARY"
run_script sync
check_eq "sync keeps valid active despite invalid backup" "$STATUS" "0"
check_contains "sync warns about stale backup" "$ERR" "keeping active"
check_contains "sync leaves active config unchanged" "$(cat "$MODDIR/config.json")" "com.local.game"

# An invalid active config is repaired from the valid backup.
printf '{not json' > "$MODDIR/config.json"
printf '{"enabled":true,"package":"com.backup.game"}' > "$PRIMARY"
chmod 0600 "$PRIMARY"
run_script sync
check_eq "sync repairs invalid active from backup" "$STATUS" "0"
check_contains "sync repaired active package" "$(cat "$MODDIR/config.json")" "com.backup.game"

# An enabled config with an invalid dump path is invalid, not a fallback.
printf '{"enabled":true,"package":"com.example.game","dumpPath":"relative/path"}' > "$MODDIR/config.json"
run_script get
check_eq "get rejects invalid dump path" "$STATUS" "1"
check_contains "get reports invalid config" "$ERR" "invalid config.json"
run_script reset

# --- syntax check the other shipped scripts --------------------------------
for f in "$ROOT/template/magisk_module/post-fs-data.sh" \
         "$ROOT/template/magisk_module/customize.sh" \
         "$ROOT/template/magisk_module/action.sh"; do
    if sh -n "$f" 2>"$TMP/sh-n.err"; then
        ok "syntax: $(basename "$f")"
    else
        fail "syntax: $(basename "$f") ($(cat "$TMP/sh-n.err"))"
    fi
done

printf '\n%d checks, %d failures\n' "$checks" "$failures"
[ "$failures" -eq 0 ]