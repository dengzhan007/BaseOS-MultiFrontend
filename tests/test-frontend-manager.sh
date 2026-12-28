#!/bin/sh
# Sandboxed tests for frontend catalog, default selection and profile uninstall.
set -eu
HERE=$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)
TMP=${TMPDIR:-/tmp}/baseos-frontend-manager-test-$$
trap 'rm -rf "$TMP"' EXIT HUP INT TERM
TF1=$TMP/card
TF2=$TMP/tf2
CATALOG=$TMP/catalog
mkdir -p "$TF1/Frontends/slot-h700/profiles" "$TF2" "$TF1/Games" "$TF1/Saves"
MANAGER=$HERE/rootfs/overlay/usr/sbin/baseos-frontend-manager
DISCOVERY=$HERE/rootfs/overlay/usr/sbin/baseos-frontend-discovery
run_manager() {
  BASEOS_DISCOVERY_LIB="$DISCOVERY" \
  BASEOS_FRONTEND_TF1="$TF1" BASEOS_FRONTEND_TF2="$TF2" \
  BASEOS_FRONTEND_CATALOG="$CATALOG" \
    sh "$MANAGER" "$@"
}
PACKAGE=$TF1/Frontends/slot-h700
: > "$PACKAGE/launch.sh"
cat > "$PACKAGE/baseos-frontend.conf" <<'EOF'
package_api=1
display_name=Slot
priority=100
volume_owner=frontend
power_owner=frontend
EOF
cat > "$PACKAGE/profiles/640-native.conf" <<'EOF'
profile_api=1
display_name=640 Native
priority=100
EOF
cat > "$PACKAGE/profiles/640x480.conf" <<'EOF'
profile_api=1
display_name=640x480
priority=200
EOF
CONFIG=$TF1/baseos.conf
cat > "$CONFIG" <<'EOF'
# Preserve unrelated card settings.
debug=no
frontend_id=slot-h700--640-native
usb_diagnostics=no
EOF
mkdir -p "$TF1/.baseos/instances/slot-h700--640-native/data"
printf 'keep me\n' > "$TF1/.baseos/instances/slot-h700--640-native/data/marker"
printf 'game\n' > "$TF1/Games/game.rom"
printf 'save\n' > "$TF1/Saves/game.srm"

fail() { echo "FAIL: $*" >&2; exit 1; }
run_manager catalog
[ "$(wc -l < "$CATALOG" | tr -d ' ')" = 2 ] || fail "catalog should contain both profiles"
grep -F -q 'slot-h700--640-native|' "$CATALOG" || fail "native profile missing from catalog"
grep -F -q 'slot-h700--640x480|' "$CATALOG" || fail "640x480 profile missing from catalog"

run_manager set-default slot-h700--640x480
grep -F -q 'frontend_id=slot-h700--640x480' "$CONFIG" || fail "default profile was not saved"
grep -F -q 'debug=no' "$CONFIG" || fail "unrelated debug setting was lost"
grep -F -q 'usb_diagnostics=no' "$CONFIG" || fail "unrelated USB setting was lost"
grep -F -q '# Preserve unrelated card settings.' "$CONFIG" || fail "user comment was lost"

# Removing one profile must retain the package-level path map while
# another profile from the same frontend package remains installed.
mkdir -p "$TF1/.baseos/frontend-paths"
printf '%s\n' 'paths_api=1' 'frontend_id=slot-h700' > "$TF1/.baseos/frontend-paths/slot-h700.conf"

# Removing the current default profile must leave the package and select
# the remaining profile as the new default.
run_manager set-default slot-h700--640-native
run_manager uninstall slot-h700--640-native
[ -d "$PACKAGE" ] || fail "package was deleted while another profile remained"
[ -f "$PACKAGE/profiles/640x480.conf" ] || fail "other profile was removed"
[ ! -e "$PACKAGE/profiles/640-native.conf" ] || fail "selected profile was not removed"
[ -f "$TF1/.baseos/instances/slot-h700--640-native/data/marker" ] || fail "profile instance data was deleted"
[ -f "$TF1/.baseos/frontend-paths/slot-h700.conf" ] || fail "removing one profile deleted the package-level path map"
[ -f "$TF1/Games/game.rom" ] || fail "shared ROM was deleted"
[ -f "$TF1/Saves/game.srm" ] || fail "shared save was deleted"
grep -F -q 'frontend_id=slot-h700--640x480' "$CONFIG" || fail "remaining profile was not selected as new default"

# Removing the last profile removes the package but still retains all user data.
run_manager uninstall slot-h700--640x480
[ ! -e "$PACKAGE" ] || fail "empty package directory was not removed"
[ "$(sed -n 's/^frontend_id=//p' "$CONFIG")" = auto ] || fail "removed default was not reset to auto"
[ ! -e "$TF1/.baseos/frontend-paths/slot-h700.conf" ] || fail "removing the last profile left its package-level path map"
[ -f "$TF1/.baseos/instances/slot-h700--640-native/data/marker" ] || fail "last-profile removal deleted instance data"
[ -f "$TF1/Games/game.rom" ] || fail "last-profile removal deleted shared ROM"
[ -f "$TF1/Saves/game.srm" ] || fail "last-profile removal deleted shared save"

# Full frontend uninstall removes every profile and the shared program package,
# but keeps every instance directory and all common game/save data.
FULL_PACKAGE=$TF1/Frontends/full-frontend
mkdir -p "$FULL_PACKAGE/profiles" "$TF1/.baseos/instances/full-frontend--one/data"
: > "$FULL_PACKAGE/launch.sh"
cat > "$FULL_PACKAGE/baseos-frontend.conf" <<'EOF'
package_api=1
display_name=Full uninstall test
priority=10
EOF
cat > "$FULL_PACKAGE/profiles/one.conf" <<'EOF'
profile_api=1
display_name=One
EOF
cat > "$FULL_PACKAGE/profiles/two.conf" <<'EOF'
profile_api=1
display_name=Two
EOF
printf 'preserve full package instance\n' > "$TF1/.baseos/instances/full-frontend--one/data/marker"
printf '%s\n' 'paths_api=1' 'frontend_id=full-frontend' > "$TF1/.baseos/frontend-paths/full-frontend.conf"
run_manager set-default full-frontend--one
run_manager uninstall-package full-frontend--one
[ ! -e "$TF1/.baseos/frontend-paths/full-frontend.conf" ] || fail "full managed package uninstall left its path map"
[ ! -e "$FULL_PACKAGE" ] || fail "full frontend uninstall left its package directory"
[ -f "$TF1/.baseos/instances/full-frontend--one/data/marker" ] || fail "full frontend uninstall deleted instance data"
[ "$(sed -n 's/^frontend_id=//p' "$CONFIG")" = auto ] || fail "full frontend uninstall did not reset the removed default"
[ -f "$TF1/Games/game.rom" ] || fail "full frontend uninstall deleted shared ROM"
[ -f "$TF1/Saves/game.srm" ] || fail "full frontend uninstall deleted shared save"

# A profile config symlink must never be followed for destructive operations.
mkdir -p "$TF1/Frontends/unsafe-package/profiles"
: > "$TF1/Frontends/unsafe-package/launch.sh"
cat > "$TF1/Frontends/unsafe-package/baseos-frontend.conf" <<'EOF'
package_api=1
display_name=Unsafe test
priority=1
EOF
printf 'profile_api=1\ndisplay_name=External target\n' > "$TMP/external-profile.conf"
ln -s "$TMP/external-profile.conf" "$TF1/Frontends/unsafe-package/profiles/external.conf"
if run_manager uninstall unsafe-package--external; then
  fail "manager accepted a symlinked profile uninstall target"
fi
[ -f "$TMP/external-profile.conf" ] || fail "symlink uninstall deleted its external target"
[ -L "$TF1/Frontends/unsafe-package/profiles/external.conf" ] || fail "symlink guard unexpectedly removed the link"

# A renamed package can carry one previous package ID. The catalog keeps the
# visible package name concise when package/profile display names match, and
# migrates the old pinned frontend_id to the new package/profile identity.
RENAMED_PACKAGE=$TF1/Frontends/LUCKLUCK-SLOT
mkdir -p "$RENAMED_PACKAGE/profiles"
: > "$RENAMED_PACKAGE/launch.sh"
cat > "$RENAMED_PACKAGE/baseos-frontend.conf" <<'EOF'
package_api=1
display_name=LUCKLUCK-SLOT
previous_package_id=slot-h700
priority=100
EOF
cat > "$RENAMED_PACKAGE/profiles/640-native.conf" <<'EOF'
profile_api=1
display_name=LUCKLUCK-SLOT
priority=100
EOF
cat > "$CONFIG" <<'EOF'
debug=no
frontend_id=slot-h700--640-native
usb_diagnostics=no
EOF
run_manager catalog
grep -F -q 'LUCKLUCK-SLOT--640-native|LUCKLUCK-SLOT|' "$CATALOG" || fail "selector label was not reduced to the package name"
grep -F -q 'frontend_id=LUCKLUCK-SLOT--640-native' "$CONFIG" || fail "legacy package default was not migrated"

# Managed packages remain visible while disabled; enable restores boot discovery.
run_manager disable-package LUCKLUCK-SLOT--640-native
[ -f "$TF1/.baseos/frontend-disabled/LUCKLUCK-SLOT--640-native" ] || fail "managed frontend disable marker missing"
run_manager catalog
grep -F -q '|managed|disabled' "$CATALOG" || fail "disabled managed profile disappeared or lost its status"
if run_manager set-default LUCKLUCK-SLOT--640-native; then
  fail "disabled managed profile was accepted as the default"
fi
. "$DISCOVERY"
baseos_frontend_scan_root "$TF1" "slot-h700--640-native" && fail "disabled managed frontend remained discoverable"
[ -f "$RENAMED_PACKAGE/launch.sh" ] || fail "disabling managed frontend changed program files"
run_manager enable-package LUCKLUCK-SLOT--640-native
[ ! -e "$TF1/.baseos/frontend-disabled/LUCKLUCK-SLOT--640-native" ] || fail "managed frontend enable marker remained"
run_manager catalog
grep -F -q '|managed|enabled' "$CATALOG" || fail "managed profile did not return to enabled state"
. "$DISCOVERY"
baseos_frontend_scan_root "$TF1" "slot-h700--640-native" || fail "re-enabled managed frontend was not discoverable"
baseos_frontend_scan_root "$TF1" "slot-h700--640-native" || fail "legacy pinned package ID did not resolve through previous_package_id"
[ "$BASEOS_SCAN_ID" = "LUCKLUCK-SLOT--640-native" ] || fail "legacy selection resolved to an unexpected package ID"

# If an old default profile is not shipped in the new single-profile package,
# BaseOS should fall back to the available default profile rather than failing
# frontend discovery. The old profile instance is still retained for opt-in
# recreation under the same profile ID.
cat > "$CONFIG" <<'EOF'
frontend_id=slot-h700--640-native-alt
EOF
. "$DISCOVERY"
baseos_frontend_scan_root "$TF1" "slot-h700--640-native-alt" || fail "normal boot could not fall back from a removed legacy default profile"
[ "$BASEOS_SCAN_ID" = "LUCKLUCK-SLOT--640-native" ] || fail "normal-boot fallback selected the wrong profile"
run_manager catalog
grep -F -q 'frontend_id=LUCKLUCK-SLOT--640-native' "$CONFIG" || fail "missing legacy profile did not fall back to the default profile"
[ -d "$TF1/.baseos/instances/slot-h700--640-native" ] || fail "old matching profile instance was not preserved"

# Creating the omitted old profile under the same ID lets the pinned legacy ID
# resolve again, and preserves the old per-profile data for the launcher migration.
cat > "$RENAMED_PACKAGE/profiles/640-native-alt.conf" <<'EOF'
profile_api=1
display_name=Extra Config
priority=90
EOF
. "$DISCOVERY"
baseos_frontend_scan_root "$TF1" "slot-h700--640-native-alt" || fail "recreated legacy profile did not resolve through the package alias"
[ "$BASEOS_SCAN_ID" = "LUCKLUCK-SLOT--640-native-alt" ] || fail "recreated profile resolved to an unexpected identity"

# A legacy archive is installed as one independent directory under
# Frontends/<name>/. The adapter, .system and Tools all belong to this bundle.
SIBLING_FRONTEND=$TF1/Frontends/KeepOtherFrontend
mkdir -p "$SIBLING_FRONTEND"
printf 'sibling frontend must survive\n' > "$SIBLING_FRONTEND/marker"
LEGACY_ROOT=$TF1/Frontends/NextUI
LEGACY_ADAPTER=$LEGACY_ROOT/.baseos/frontends/nextui
mkdir -p "$LEGACY_ADAPTER" "$LEGACY_ROOT/.system/h700" "$LEGACY_ROOT/Tools/h700"
printf '%s\n' '#!/bin/sh' 'exit 0' > "$LEGACY_ADAPTER/launch.sh"
cat > "$LEGACY_ADAPTER/manifest.conf" <<'EOF'
adapter_api=1
priority=120
volume_owner=system
power_owner=system
EOF
printf 'nextui payload\n' > "$LEGACY_ROOT/.system/h700/nextui.elf"
printf 'shared tool\n' > "$LEGACY_ROOT/Tools/h700/tool"
run_manager catalog
grep -F -q 'nextui|nextui|nextui|legacy|' "$CATALOG" || fail "legacy adapter under wrapper root was missing from the selector catalog"
. "$DISCOVERY"
baseos_frontend_scan_root "$TF1" nextui || fail "runtime discovery did not find the old NextUI wrapper layout"
[ "$BASEOS_SCAN_DIR" = "$LEGACY_ADAPTER" ] || fail "runtime discovery selected an unexpected legacy adapter directory"
run_manager set-default nextui
grep -F -q 'frontend_id=nextui' "$CONFIG" || fail "plain legacy adapter ID was not accepted as a default"
run_manager disable-legacy nextui
[ -f "$LEGACY_ROOT/.baseos/frontends-disabled/nextui" ] || fail "legacy adapter disable marker was not created"
[ -f "$LEGACY_ADAPTER/launch.sh" ] || fail "disabling legacy adapter deleted its original files"
[ -f "$LEGACY_ROOT/.system/h700/nextui.elf" ] || fail "disabling legacy adapter touched shared frontend payload"
run_manager catalog
grep -F -q 'nextui|nextui|nextui|legacy|' "$CATALOG" || fail "disabled legacy adapter disappeared from selector catalog"
grep -F -q '|legacy-adapter|disabled' "$CATALOG" || fail "legacy adapter disabled status was not exposed"
[ "$(sed -n 's/^frontend_id=//p' "$CONFIG" | tail -n 1)" != nextui ] || fail "disabled default adapter was left pinned"
. "$DISCOVERY"
baseos_frontend_scan_root "$TF1" nextui && fail "disabled legacy adapter remained discoverable at boot"
grep -F -q '|legacy-adapter|disabled' "$CATALOG" || fail "legacy adapter disabled status was not exposed"
run_manager enable-legacy nextui
[ ! -e "$LEGACY_ROOT/.baseos/frontends-disabled/nextui" ] || fail "re-enabling legacy adapter left its marker"
run_manager catalog
grep -F -q '|legacy-adapter|enabled' "$CATALOG" || fail "legacy adapter did not return to enabled state"
mkdir -p "$TF1/.baseos/frontend-paths"
printf '%s\n' 'paths_api=1' 'frontend_id=nextui' > "$TF1/.baseos/frontend-paths/nextui.conf"
run_manager delete-legacy-adapter nextui
[ ! -e "$TF1/.baseos/frontend-paths/nextui.conf" ] || fail "legacy frontend deletion left its BaseOS path map"
[ ! -e "$LEGACY_ROOT" ] || fail "confirmed legacy frontend deletion left its bundle directory"
[ ! -e "$LEGACY_ROOT/.system/h700/nextui.elf" ] || fail "legacy frontend deletion left bundled .system payload"
[ ! -e "$LEGACY_ROOT/Tools/h700/tool" ] || fail "legacy frontend deletion left bundled Tools payload"
[ -d "$TF1/Frontends" ] || fail "legacy frontend deletion removed the Frontends container"
[ -f "$SIBLING_FRONTEND/marker" ] || fail "legacy frontend deletion removed a separate frontend directory"
[ -d "$RENAMED_PACKAGE" ] || fail "legacy frontend deletion removed the separate LUCKLUCK-SLOT frontend"
[ -f "$TF1/Games/game.rom" ] || fail "legacy frontend deletion removed shared Games"
[ -f "$TF1/Saves/game.srm" ] || fail "legacy frontend deletion removed shared Saves"

# On-device profile management uses the selected profile as a template.
# Creating and renaming profiles must preserve the package launcher and the
# original profile configuration while only changing BaseOS profile metadata.
LIFECYCLE_PACKAGE=$TF1/Frontends/profile-lifecycle
mkdir -p "$LIFECYCLE_PACKAGE/profiles"
: > "$LIFECYCLE_PACKAGE/launch.sh"
cat > "$LIFECYCLE_PACKAGE/baseos-frontend.conf" <<'EOF'
package_api=1
display_name=Profile lifecycle
priority=100
EOF
cat > "$LIFECYCLE_PACKAGE/profiles/base.conf" <<'EOF'
profile_api=1
display_name=Base
priority=100
volume_owner=frontend
power_owner=system
EOF
run_manager catalog
run_manager create-profile profile-lifecycle--base arcade-mode "Arcade Mode"
[ -f "$LIFECYCLE_PACKAGE/profiles/arcade-mode.conf" ] || fail "create-profile did not create a profile config"
grep -F -q 'display_name=Arcade Mode' "$LIFECYCLE_PACKAGE/profiles/arcade-mode.conf" || fail "new profile display name was not saved"
grep -F -q 'volume_owner=frontend' "$LIFECYCLE_PACKAGE/profiles/arcade-mode.conf" || fail "new profile did not inherit its template settings"
run_manager catalog
grep -F -q 'profile-lifecycle--arcade-mode|' "$CATALOG" || fail "new profile was not added to the catalog"
run_manager rename-profile profile-lifecycle--arcade-mode "Arcade Cabinet"
grep -F -q 'display_name=Arcade Cabinet' "$LIFECYCLE_PACKAGE/profiles/arcade-mode.conf" || fail "rename-profile did not update the display name"
run_manager catalog
grep -F -q 'profile-lifecycle--arcade-mode|Profile lifecycle / Arcade Cabinet|' "$CATALOG" || fail "renamed profile label was not refreshed in the catalog"
run_manager uninstall profile-lifecycle--arcade-mode
[ ! -e "$LIFECYCLE_PACKAGE/profiles/arcade-mode.conf" ] || fail "created profile could not be uninstalled"
[ -f "$LIFECYCLE_PACKAGE/profiles/base.conf" ] || fail "uninstalling created profile removed the template profile"
[ -f "$LIFECYCLE_PACKAGE/launch.sh" ] || fail "uninstalling a profile removed the shared frontend program"

# Compatibility sidecars store profile configs separately from the original
# frontend payload. Profile creation, rename and individual removal must use
# the sidecar directory, while deleting the last profile also removes the
# compatibility wrapper and isolated frontend payload.
COMPAT_META=$TF1/.baseos/compat/compat-profile
COMPAT_PROGRAM=$TF1/Frontends/compat-profile-payload
mkdir -p "$COMPAT_META/profiles" "$COMPAT_PROGRAM/System"
printf 'compat frontend payload\n' > "$COMPAT_PROGRAM/System/frontend"
# Compatibility sidecars must include their generated launcher as part of
# the package contract; discovery intentionally rejects incomplete wrappers.
cat > "$COMPAT_META/launch.sh" <<'EOF'
#!/bin/sh
exit 0
EOF
cat > "$COMPAT_META/baseos-frontend.conf" <<'EOF'
package_api=1
compat_api=1
display_name=Compatibility Frontend
compat_source=compat-profile-payload
compat_entrypoint=System/frontend
compat_mode=binary-card
priority=90
volume_owner=system
power_owner=system
EOF
cat > "$COMPAT_META/profiles/base.conf" <<'EOF'
profile_api=1
display_name=Base
priority=100
EOF
run_manager catalog
grep -F -q 'compat-profile--base|Compatibility Frontend / Base|' "$CATALOG" || fail "compatibility profile was not catalogued"
run_manager create-profile compat-profile--base arcade "Arcade Mode"
[ -f "$COMPAT_META/profiles/arcade.conf" ] || fail "compatibility profile was not created in its sidecar directory"
grep -F -q 'display_name=Arcade Mode' "$COMPAT_META/profiles/arcade.conf" || fail "compatibility profile display name was not saved"
run_manager rename-profile compat-profile--arcade "Arcade Cabinet"
grep -F -q 'display_name=Arcade Cabinet' "$COMPAT_META/profiles/arcade.conf" || fail "compatibility profile rename failed"
run_manager uninstall compat-profile--arcade
[ ! -e "$COMPAT_META/profiles/arcade.conf" ] || fail "compatibility profile could not be individually removed"
[ -f "$COMPAT_META/profiles/base.conf" ] || fail "removing compatibility profile deleted its sibling profile"
[ -f "$COMPAT_PROGRAM/System/frontend" ] || fail "removing compatibility profile deleted its shared frontend payload"
run_manager set-default compat-profile--base
run_manager uninstall compat-profile--base
[ ! -e "$COMPAT_META" ] || fail "removing the last compatibility profile left its BaseOS wrapper"
[ ! -e "$COMPAT_PROGRAM" ] || fail "removing the last compatibility profile left its isolated frontend payload"
[ "$(sed -n 's/^frontend_id=//p' "$CONFIG" | tail -n 1)" != compat-profile--base ] || fail "deleted compatibility default remained pinned"

# The selector renames the frontend folder itself (R1) instead of only the
# profile label. The folder, the instance data and the saved default all have
# to follow, and the new folder name has to be a legal package id.
RENAME_SOURCE=$TF1/Frontends/rename-src
mkdir -p "$RENAME_SOURCE/profiles" "$TF1/.baseos/instances/rename-src--base/data"
: > "$RENAME_SOURCE/launch.sh"
cat > "$RENAME_SOURCE/baseos-frontend.conf" <<'EOF'
package_api=1
display_name=Rename Source
priority=100
EOF
cat > "$RENAME_SOURCE/profiles/base.conf" <<'EOF'
profile_api=1
display_name=Base
priority=100
EOF
printf 'keep\n' > "$TF1/.baseos/instances/rename-src--base/data/marker"
run_manager catalog
run_manager set-default rename-src--base
run_manager rename-package rename-src--base rename-dst
[ -d "$TF1/Frontends/rename-dst" ] || fail "rename-package did not move the frontend folder"
[ ! -e "$RENAME_SOURCE" ] || fail "rename-package left the old frontend folder behind"
[ -f "$TF1/.baseos/instances/rename-dst--base/data/marker" ] || fail "rename-package did not move the frontend instance data"
grep -F -q 'rename-dst--base|' "$CATALOG" || fail "catalog did not pick up the renamed frontend"
[ "$(sed -n 's/^frontend_id=//p' "$CONFIG" | tail -n 1)" = rename-dst--base ] || fail "renamed frontend did not keep the saved default"
if run_manager rename-package rename-dst--base "bad name"; then
  fail "rename-package accepted an invalid frontend name"
fi

# Compatibility packages must move as one identity. Renaming only the program
# folder used to leave the old sidecar in the catalog, and deleting that stale
# row then removed the renamed program directory.
CR_META=$TF1/.baseos/compat/rename-compat
CR_PROGRAM=$TF1/Frontends/rename-compat
mkdir -p "$CR_META/profiles" "$CR_PROGRAM/System" \
  "$TF1/.baseos/instances/rename-compat--default/data" \
  "$TF1/.baseos/payload"
: > "$CR_PROGRAM/System/launch_frontend.sh"
cat > "$CR_META/baseos-frontend.conf" <<'EOF'
package_api=1
display_name=Compat Rename
compat_api=1
compat_source=rename-compat
compat_entrypoint=System/launch_frontend.sh
compat_mode=script-card
priority=100
EOF
cat > "$CR_META/profiles/default.conf" <<'EOF'
profile_api=1
display_name=Compat Rename
priority=100
EOF
cat > "$CR_META/launch.sh" <<EOF
BASEOS_COMPAT_PROGRAM_DIR='$TF1/Frontends/rename-compat'
EOF
printf 'keep\n' > "$TF1/.baseos/instances/rename-compat--default/data/marker"
printf 'payload_api=1\npath=Private\n' > "$TF1/.baseos/payload/rename-compat.conf"
run_manager catalog
rows_before=$(wc -l < "$CATALOG" | tr -d ' ')
grep -F -q 'rename-compat--default|' "$CATALOG" || fail "compatibility rename source was not catalogued"
run_manager set-default rename-compat--default
run_manager rename-package rename-compat--default renamed-compat
[ -d "$TF1/Frontends/renamed-compat" ] || fail "compatibility program folder was not renamed"
[ ! -e "$CR_PROGRAM" ] || fail "old compatibility program folder remained"
[ -d "$TF1/.baseos/compat/renamed-compat" ] || fail "compatibility sidecar was not renamed"
[ ! -e "$CR_META" ] || fail "old compatibility sidecar remained"
grep -F -q 'compat_source=renamed-compat' "$TF1/.baseos/compat/renamed-compat/baseos-frontend.conf" ||
  fail "compatibility source was not updated"
grep -F -q 'Frontends/renamed-compat' "$TF1/.baseos/compat/renamed-compat/launch.sh" ||
  fail "compatibility launcher still points at the old folder"
[ -f "$TF1/.baseos/instances/renamed-compat--default/data/marker" ] ||
  fail "compatibility instance data did not follow the rename"
[ ! -e "$TF1/.baseos/instances/rename-compat--default" ] ||
  fail "old compatibility instance data remained"
[ -f "$TF1/.baseos/payload/renamed-compat.conf" ] ||
  fail "compatibility payload manifest did not follow the rename"
[ "$(sed -n 's/^frontend_id=//p' "$CONFIG" | tail -n 1)" = renamed-compat--default ] ||
  fail "renamed compatibility frontend did not keep the saved default"
grep -F -q 'renamed-compat--default|' "$CATALOG" ||
  fail "catalog did not pick up the renamed compatibility frontend"
if grep -F -q 'rename-compat--default|' "$CATALOG"; then
  fail "rename left a duplicate row under the old package id"
fi
[ "$(wc -l < "$CATALOG" | tr -d ' ')" = "$rows_before" ] ||
  fail "rename changed the catalog row count (duplicate or lost entry)"

# A sidecar whose compat_source points at another package must never be
# allowed to delete that package's program directory.
BAD_META=$TF1/.baseos/compat/inconsistent
mkdir -p "$BAD_META/profiles"
cat > "$BAD_META/baseos-frontend.conf" <<'EOF'
package_api=1
display_name=Inconsistent
compat_api=1
compat_source=renamed-compat
compat_entrypoint=System/launch_frontend.sh
compat_mode=script-card
priority=50
EOF
cat > "$BAD_META/profiles/default.conf" <<'EOF'
profile_api=1
display_name=Inconsistent
priority=100
EOF
run_manager catalog
if run_manager uninstall inconsistent--default; then
  fail "manager removed a frontend through a mismatched compat_source"
fi
[ -d "$TF1/Frontends/renamed-compat" ] ||
  fail "mismatched sidecar deleted another frontend's program directory"

echo "PASS: frontend manager catalog, profile/full uninstall, legacy adapter selector lifecycle, data retention, package rename/default migration and symlink guard"
