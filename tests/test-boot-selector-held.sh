#!/bin/sh
# Bounded-wait boot selector tests.
#
# A counting `sleep` stub is placed first on PATH so every scenario is
# deterministic: no test depends on wall-clock timing or on the host's sleep
# supporting fractional seconds. The stub materialises a GPIO state file on a
# chosen poll count, which is how "file/line appears late" is simulated.
set -eu

HERE="$(cd "$(dirname "$0")/.." && pwd)"
SCRIPT="$HERE/rootfs/overlay/usr/sbin/boot-selector-held"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

BIN="$TMP/bin"
mkdir -p "$BIN"
cat > "$BIN/sleep" <<'STUB'
#!/bin/sh
c=0
[ ! -f "$STUB_COUNT" ] || read -r c < "$STUB_COUNT"
c=$((c + 1))
printf '%s\n' "$c" > "$STUB_COUNT"
if [ -n "${STUB_APPEAR_AFTER:-}" ] && [ "$c" -ge "$STUB_APPEAR_AFTER" ] \
	&& [ -n "${STUB_CONTENT:-}" ] && [ -f "$STUB_CONTENT" ]; then
	cat "$STUB_CONTENT" > "$GPIO"
fi
exit 0
STUB
chmod +x "$BIN/sleep"

# Exact formatting as captured from the device's /sys/kernel/debug/gpio.
HEADER='gpiochip1: GPIOs 0-287, parent: platform/pio, pio:'
L1_HI=' gpio-10  (                    |GPIO Key L1         ) in  hi    '
L1_LO=' gpio-10  (                    |GPIO Key L1         ) in  lo    '
R1_HI=' gpio-12  (                    |GPIO Key R1         ) in  hi    '
R1_LO=' gpio-12  (                    |GPIO Key R1         ) in  lo    '
L2_LO=' gpio-11  (                    |GPIO Key L2         ) in  lo    '
L2_HI=' gpio-11  (                    |GPIO Key L2         ) in  hi    '
Y_LO=' gpio-20  (                    |GPIO Key y          ) in  lo    '
VOLUP_LO=' gpio-30  (                    |GPIO Key Vol up     ) in  lo    '
MENU_LO=' gpio-131 (                    |GPIO Key Menu       ) in  lo    '
OTHER=' gpio-207 (                    |wlan_hostwake       ) in  lo    '

fail() { echo "FAIL: $*" >&2; exit 1; }

# run CASE TRIES [APPEAR_AFTER] [CONTENT_FILE] [CONFIG_FILE]
# State files live under $TMP/gpio-<CASE> and $TMP/count-<CASE>.
run() {
	case_id=$1
	tries=$2
	appear_after=${3:-}
	content=${4:-}
	config=${5:-$TMP/no-config}
	count="$TMP/count-$case_id"
	gpio="$TMP/gpio-$case_id"
	env PATH="$BIN:$PATH" \
		STUB_COUNT="$count" \
		STUB_APPEAR_AFTER="$appear_after" \
		STUB_CONTENT="$content" \
		GPIO="$gpio" \
		BASEOS_GPIO_DEBUG="$gpio" \
		BASEOS_FRONTEND_CONFIG="$config" \
		BASEOS_GPIO_WAIT_TRIES="$tries" \
		BASEOS_GPIO_WAIT_INTERVAL=0.01 \
		sh "$SCRIPT"
}

expect_held() { run "$@" || fail "$1: selector was not requested"; echo "ok: $1 -> held"; }
expect_not_held() { if run "$@"; then fail "$1: selector requested unexpectedly"; fi; echo "ok: $1 -> not held"; }

# --- 1. L1 pressed (real device output format) -------------------------------
printf '%s\n' "$HEADER" "$L1_LO" "$R1_HI" > "$TMP/gpio-l1"
expect_held l1 20

# --- 2. R1 pressed -----------------------------------------------------------
printf '%s\n' "$HEADER" "$L1_HI" "$R1_LO" > "$TMP/gpio-r1"
expect_held r1 20

# --- 3. Both pressed ---------------------------------------------------------
printf '%s\n' "$HEADER" "$L1_LO" "$R1_LO" > "$TMP/gpio-both"
expect_held both 20

# --- 4. Neither pressed ------------------------------------------------------
printf '%s\n' "$HEADER" "$L1_HI" "$R1_HI" > "$TMP/gpio-released"
expect_not_held released 5

# --- 5. Lookalike label / reserved MENU key ----------------------------------
printf '%s\n' "$HEADER" ' gpio-99  (                    |GPIO Key L1 LED     ) in  lo' \
	"$MENU_LO" > "$TMP/gpio-wrong"
expect_not_held wrong 5

# --- 6. Full real-device dump with an unrelated active-low line ---------------
printf '%s\n' "$HEADER" "$L1_HI" "$R1_HI" "$OTHER" > "$TMP/gpio-realmix"
expect_not_held realmix 5

# --- 7. GPIO file never exists ------------------------------------------------
expect_not_held nofile 5

# --- 8. GPIO file exists but GPIO Key lines never appear ----------------------
printf '%s\n' "$HEADER" "$OTHER" > "$TMP/gpio-nolines"
expect_not_held nolines 5

# --- 9. GPIO file appears late ------------------------------------------------
printf '%s\n' "$HEADER" "$L1_LO" > "$TMP/content-latefile"
expect_held latefile 20 3 "$TMP/content-latefile"

# --- 10. L1/R1 lines appear late ----------------------------------------------
printf '%s\n' "$HEADER" "$OTHER" > "$TMP/gpio-latelines"
printf '%s\n' "$HEADER" "$OTHER" "$R1_LO" > "$TMP/content-latelines"
expect_held latelines 20 3 "$TMP/content-latelines"

# --- 11. Timeout is bounded (no infinite wait) --------------------------------
# With no GPIO file and no content, the loop must stop after TRIES-1 sleeps and
# fail closed. The stub's counter proves the bound was honoured.
if run timeout 7; then fail "timeout: selector must not be requested"; fi
read -r sleeps < "$TMP/count-timeout"
[ "$sleeps" -eq 6 ] || fail "timeout: expected 6 bounded sleeps, got $sleeps"
echo "ok: timeout -> bounded after $sleeps sleeps"

# --- 12. First-pass success incurs no extra sleep -----------------------------
[ ! -s "$TMP/count-l1" ] || fail "L1 pressed should not sleep"
echo "ok: normal held path -> zero extra sleeps"

# --- 13. Custom selector_key (single key, case-insensitive, multi-word) -------
printf 'selector_key=L2\n' > "$TMP/cfg-l2"
printf '%s\n' "$HEADER" "$L1_LO" "$L2_HI" > "$TMP/gpio-custom-miss"
expect_not_held custom-miss 5 '' '' "$TMP/cfg-l2"
printf '%s\n' "$HEADER" "$L1_HI" "$L2_LO" > "$TMP/gpio-custom-hit"
expect_held custom-hit 5 '' '' "$TMP/cfg-l2"

printf 'selector_key=Y\n' > "$TMP/cfg-y"
printf '%s\n' "$HEADER" "$L1_HI" "$Y_LO" > "$TMP/gpio-custom-y"
expect_held custom-y 5 '' '' "$TMP/cfg-y"

printf 'selector_key=VOL_UP\n' > "$TMP/cfg-volup"
printf '%s\n' "$HEADER" "$L1_HI" "$VOLUP_LO" > "$TMP/gpio-custom-volup"
expect_held custom-volup 5 '' '' "$TMP/cfg-volup"

# --- 14. Missing configured key on ready gpio-keys incurs zero sleeps ---------
printf 'selector_key=VOL_UP\n' > "$TMP/cfg-missing-key"
printf '%s\n' "$HEADER" "$L1_HI" "$R1_HI" > "$TMP/gpio-missing-key"
expect_not_held missing-key 10 '' '' "$TMP/cfg-missing-key"
[ ! -s "$TMP/count-missing-key" ] || fail "missing configured key should not stall boot"
echo "ok: missing configured key -> zero extra sleeps"

# --- 15. Reserved MENU in config falls back to default L1/R1 ------------------
printf 'selector_key=MENU\n' > "$TMP/cfg-menu"
printf '%s\n' "$HEADER" "$L1_HI" "$MENU_LO" > "$TMP/gpio-menu-ignored"
expect_not_held menu-ignored 5 '' '' "$TMP/cfg-menu"
printf '%s\n' "$HEADER" "$L1_LO" "$MENU_LO" > "$TMP/gpio-menu-fallback"
expect_held menu-fallback 5 '' '' "$TMP/cfg-menu"

# --- 16. Packaging contract: the script must reach the image executable ------
# rcS guards the call with `[ -x /usr/sbin/boot-selector-held ]`. A 100644 blob
# or a missing chmod in build-rootfs.sh makes that guard silently false: the
# key detection never runs and the selector can never open. Assert all three
# links in the chain so the failure cannot come back unnoticed.
case "$(git -C "$HERE" ls-files -s rootfs/overlay/usr/sbin/boot-selector-held 2>/dev/null \
        | awk '{print $1}')" in
  100755|100755*) : ;;
  *) fail "boot-selector-held must be mode 100755 in git (rcS checks -x)" ;;
esac
grep -q 'boot-selector-held' "$HERE/build/scripts/build-rootfs.sh" \
  || fail "build-rootfs.sh must mention boot-selector-held in chmod and guard lists"
chmod_count=$(grep -c 'boot-selector-held' "$HERE/build/scripts/build-rootfs.sh" || true)
[ "$chmod_count" -ge 2 ] \
  || fail "build-rootfs.sh must chmod and guard boot-selector-held (found $chmod_count references)"
echo "ok: boot-selector-held executable in git and in the rootfs packaging lists"

echo "boot-selector-held tests passed"

# Keep this test in the normal RG34XX validation sequence.
