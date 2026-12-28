#!/bin/sh
# Host-side tests for the generic frontend adapter contract.
set -eu
TEST_ROOT=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
. "$TEST_ROOT/rootfs/overlay/usr/sbin/baseos-frontend-discovery"
TMP=${TMPDIR:-/tmp}/baseos-adapter-test-$$
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
mkdir -p "$TMP/card/.baseos/frontends/alpha" "$TMP/card/.baseos/frontends/beta" "$TMP/card/.baseos/frontends/-bad" "$TMP/card/.baseos/frontends/unsupported" "$TMP/card/.baseos/frontends/old-adapter" "$TMP/card/wrapper/.baseos/frontends/gamma" "$TMP/card/baseos/frontends/visible" "$TMP/card/baseos/frontends/alpha"
: > "$TMP/card/.baseos/frontends/alpha/launch.sh"
: > "$TMP/card/.baseos/frontends/beta/launch.sh"
: > "$TMP/card/.baseos/frontends/-bad/launch.sh"
: > "$TMP/card/.baseos/frontends/unsupported/launch.sh"
: > "$TMP/card/.baseos/frontends/old-adapter/launch.sh"
: > "$TMP/card/baseos/frontends/visible/launch.sh"
: > "$TMP/card/wrapper/.baseos/frontends/gamma/launch.sh"
: > "$TMP/card/baseos/frontends/alpha/launch.sh"
cat > "$TMP/card/.baseos/frontends/alpha/manifest.conf" <<'EOF'
adapter_api=1
priority=100
volume_owner=system
power_owner=system
EOF
cat > "$TMP/card/.baseos/frontends/beta/manifest.conf" <<'EOF'
adapter_api=1
priority=900
volume_owner=frontend
power_owner=frontend
EOF
cat > "$TMP/card/.baseos/frontends/-bad/manifest.conf" <<'EOF'
adapter_api=1
priority=9999
EOF
cat > "$TMP/card/.baseos/frontends/unsupported/manifest.conf" <<'EOF'
adapter_api=99
priority=9999
EOF
cat > "$TMP/card/wrapper/.baseos/frontends/gamma/manifest.conf" <<'EOF'
adapter_api=1
priority=200
volume_owner=frontend
power_owner=system
EOF
fail() { echo "FAIL: $*" >&2; exit 1; }
baseos_frontend_load_manifest "$TMP/card/.baseos/frontends/alpha" || fail "default adapter rejected"
[ "$BASEOS_ADAPTER_ID" = alpha ] || fail "wrong adapter ID"
[ "$BASEOS_ADAPTER_PRIORITY" = 100 ] || fail "wrong default priority"
baseos_frontend_scan_root "$TMP/card" auto || fail "automatic scan found nothing"
[ "$BASEOS_SCAN_ID" = beta ] || fail "priority winner should be beta"
[ "$BASEOS_SCAN_VOLUME_OWNER" = frontend ] || fail "volume ownership not loaded"
[ "$BASEOS_SCAN_POWER_OWNER" = frontend ] || fail "power ownership not loaded"
baseos_frontend_scan_root "$TMP/card" alpha || fail "pinned adapter not found"
[ "$BASEOS_SCAN_ID" = alpha ] || fail "frontend_id pin was ignored"
[ "$BASEOS_SCAN_DIR" = "$TMP/card/.baseos/frontends/alpha" ] || fail "canonical path should win over alias"
baseos_frontend_scan_root "$TMP/card" old-adapter || fail "manifest-free legacy adapter not found"
[ "$BASEOS_SCAN_PRIORITY" = 100 ] || fail "legacy adapter default priority wrong"
[ "$BASEOS_SCAN_VOLUME_OWNER" = system ] || fail "legacy adapter default volume owner wrong"
baseos_frontend_scan_root "$TMP/card" visible || fail "visible alias adapter not found"
[ "$BASEOS_SCAN_ROOT" = "$TMP/card" ] || fail "visible alias root not returned"
baseos_frontend_scan_root "$TMP/card" gamma || fail "nested adapter not found"
[ "$BASEOS_SCAN_ROOT" = "$TMP/card/wrapper" ] || fail "nested frontend root not returned"
baseos_frontend_scan_root "$TMP/card" -bad && fail "invalid adapter ID accepted"
baseos_frontend_scan_root "$TMP/card" unsupported && fail "unsupported API accepted"

# A selector disable marker hides the adapter at runtime without deleting it.
mkdir -p "$TMP/card/.baseos/frontends-disabled"
: > "$TMP/card/.baseos/frontends-disabled/alpha"
baseos_frontend_scan_root "$TMP/card" alpha && fail "disabled adapter was still selectable at runtime"
rm -f "$TMP/card/.baseos/frontends-disabled/alpha"
baseos_frontend_scan_root "$TMP/card" alpha || fail "adapter did not return after re-enabling"

# A complete legacy frontend may live under Frontends/<name>/, not directly
# under the card root or its first-level wrapper. Discovery must reach it.
NESTED_ROOT=$TMP/card/Frontends/NextUI
NESTED_ADAPTER=$NESTED_ROOT/.baseos/frontends/nextui
mkdir -p "$NESTED_ADAPTER" "$NESTED_ROOT/.system/h700" "$NESTED_ROOT/Tools/h700"
: > "$NESTED_ADAPTER/launch.sh"
cat > "$NESTED_ADAPTER/manifest.conf" <<'EOF'
adapter_api=1
priority=150
volume_owner=system
power_owner=system
EOF
baseos_frontend_scan_root "$TMP/card" nextui || fail "legacy adapter under Frontends/<name>/ was not discovered"
[ "$BASEOS_SCAN_ROOT" = "$NESTED_ROOT" ] || fail "nested legacy adapter returned the wrong frontend bundle root"
[ "$BASEOS_SCAN_DIR" = "$NESTED_ADAPTER" ] || fail "nested legacy adapter returned the wrong adapter directory"

# Cached selection stays fast until one of the adapter trees changes.
CACHE=$TMP/selection-cache
: > "$CACHE"
baseos_frontend_tree_changed_since "$TMP/card" "$CACHE" && fail "unchanged adapter tree invalidated cache"
sleep 1
mkdir "$TMP/card/.baseos/frontends/delta"
: > "$TMP/card/.baseos/frontends/delta/launch.sh"
baseos_frontend_tree_changed_since "$TMP/card" "$CACHE" || fail "new adapter directory did not invalidate cache"
touch "$CACHE"
sleep 1
printf '%s\n' 'priority=500' >> "$TMP/card/.baseos/frontends/alpha/manifest.conf"
baseos_frontend_tree_changed_since "$TMP/card" "$CACHE" || fail "manifest update did not invalidate cache"
touch "$CACHE"
sleep 1
mkdir -p "$TMP/card/Frontends/ExtraFrontend/.baseos/frontends/extra"
: > "$TMP/card/Frontends/ExtraFrontend/.baseos/frontends/extra/launch.sh"
baseos_frontend_tree_changed_since "$TMP/card" "$CACHE" || fail "new nested frontend bundle did not invalidate cache"
# The H700 session consumes the catalog and selector APIs, and its
# inittab keeps background boot output away from the framebuffer UI.
SESSION="$TEST_ROOT/rootfs/overlay/usr/sbin/frontend-session"
grep -Fq '/usr/sbin/baseos-frontend-manager catalog' "$SESSION" || fail "frontend supervisor does not build the multi-frontend catalog"
grep -Fq '/usr/sbin/baseos-control-center --selector' "$SESSION" || fail "frontend supervisor does not expose the selector"
grep -Fq 'boot selector requested by L1/R1' "$SESSION" || fail "frontend supervisor does not preserve the L1/R1 selector request"
INITTAB="$TEST_ROOT/rootfs/overlay/etc/inittab"
grep -Fq '::sysinit:/usr/sbin/baseos-init sysinit' "$INITTAB" || fail "inittab does not start H700 baseos-init"
grep -Fq '::respawn:/usr/sbin/baseos-init frontend' "$INITTAB" || fail "inittab does not respawn the H700 frontend supervisor"

# The H700 boot selector is a single-key shoulder shortcut: either L1
# or R1 enters it. MENU-triggered USB storage keeps priority in rcS.
CONTROL_CENTER="$TEST_ROOT/rootfs/src/baseos-control-center.c"
RCS="$TEST_ROOT/rootfs/src/baseos-init.c"
grep -Fq '(has_west && down_west) || (has_z && down_z)' "$CONTROL_CENTER" \
  || fail "boot selector must accept L1 OR R1, not require both"
grep -Fq '/usr/sbin/boot-selector-held' "$RCS" \
  || fail "rcS does not sample the GPIO shoulder selector request"
grep -Fq 'if (!usb_storage_mode)' "$RCS" \
  || fail "shoulder selector request is not gated behind USB-storage priority"
grep -Fq 'boot selector requested by L1/R1' "$SESSION" \
  || fail "frontend session does not consume the one-shot shoulder request"

echo "PASS: generic frontend adapter discovery"
