#!/bin/sh
set -eu

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
HELPER="$ROOT/rootfs/overlay/usr/sbin/baseos-frontend-paths"
TMP=${TMPDIR:-/tmp}/baseos-frontend-paths-test-$$
trap 'rm -rf "$TMP"' EXIT HUP INT TERM

CARD=$TMP/card
PROGRAM=$CARD/Frontends/NextUI
USERDATA=$PROGRAM/.baseos/userdata
mkdir -p "$PROGRAM/.system/h700/cores" "$PROGRAM/Tools/h700" "$USERDATA" "$CARD/Games/FC"
: > "$PROGRAM/.system/h700/cores/.keep"
printf '%s\n' 'test-core-binary' > "$PROGRAM/.system/h700/cores/test_libretro.so"
: > "$PROGRAM/Tools/h700/.keep"
printf '%s\n' "test-rom" > "$CARD/Games/FC/test.rom"

fail() {
  echo "FAIL: $*" >&2
  exit 1
}

[ -f "$HELPER" ] || fail "frontend path-map helper is missing"
sh "$HELPER" scan "$CARD" NextUI "$PROGRAM" || fail "initial path-map scan failed"

MAP=$CARD/.baseos/frontend-paths/NextUI.conf
[ -f "$MAP" ] || fail "BaseOS did not generate a path-map file"
grep -qx 'paths_api=1' "$MAP" || fail "path-map API version missing"
grep -qx 'frontend_id=NextUI' "$MAP" || fail "path-map frontend identity missing"
grep -qx 'games_target=Roms' "$MAP" || fail "legacy Roms target was not detected"
grep -qx 'system_target=.system' "$MAP" || fail "legacy .system target was not detected"
grep -qx 'tools_target=Tools' "$MAP" || fail "legacy Tools target was not detected"
grep -qx 'cores_target=.system/h700/cores' "$MAP" || fail "H700 core target was not detected"
grep -qx 'share_bios=yes' "$MAP" || fail "BIOS is not shared by default"
grep -qx 'share_cheats=yes' "$MAP" || fail "Cheats are not shared by default"
grep -qx 'share_overlays=yes' "$MAP" || fail "Overlays are not shared by default"
grep -qx 'share_shaders=yes' "$MAP" || fail "Shaders are not shared by default"

# The scan is idempotent and must preserve user changes to the BaseOS-owned map.
printf '%s\n' '# user edit is preserved' >> "$MAP"
cp "$MAP" "$TMP/map.before"
sh "$HELPER" scan "$CARD" NextUI "$PROGRAM" || fail "repeat path-map scan failed"
cmp -s "$MAP" "$TMP/map.before" || fail "repeat scan overwrote the user's map edit"

# Apply only temporary frontend-facing aliases. The canonical Games and Saves
# trees remain the source of truth and are never copied or moved.
sh "$HELPER" apply "$CARD" "$PROGRAM" "$MAP" "$USERDATA" || fail "path-map apply failed"
[ -L "$CARD/Roms" ] || fail "Roms alias was not created"
[ "$(readlink "$CARD/Roms")" = "$CARD/Games" ] || fail "Roms does not point to canonical Games"
[ -L "$CARD/.system" ] || fail ".system alias was not created"
[ "$(readlink "$CARD/.system")" = "$PROGRAM/.system" ] || fail ".system does not point to the frontend's bundled system tree"
[ -L "$CARD/Tools" ] || fail "Tools alias was not created"
[ "$(readlink "$CARD/Tools")" = "$PROGRAM/Tools" ] || fail "Tools does not point to the frontend's bundled tools"
[ -L "$CARD/.userdata" ] || fail ".userdata alias was not created"
[ "$(readlink "$CARD/.userdata")" = "$USERDATA" ] || fail ".userdata does not point to the frontend-private userdata"
[ -f "$CARD/Roms/FC/test.rom" ] || fail "legacy Roms path cannot see the shared Games library"

# Cleanup removes only aliases created by this helper and preserves both
# frontend payload files and canonical shared game files.
sh "$HELPER" cleanup "$CARD" || fail "path-map cleanup failed"
for alias in Roms .system Tools .userdata; do
  [ ! -L "$CARD/$alias" ] || fail "temporary alias survived cleanup: $alias"
done
[ -f "$PROGRAM/.system/h700/cores/.keep" ] || fail "frontend system files were modified"
[ -f "$PROGRAM/Tools/h700/.keep" ] || fail "frontend Tools files were modified"
[ -f "$CARD/Games/FC/test.rom" ] || fail "shared Games data was modified"
[ -f "$MAP" ] || fail "persistent path-map config was removed during cleanup"
[ -f "$CARD/.baseos/shared/cores/h700/test_libretro.so" ] || fail "frontend core was not imported into the shared library"
# A per-category "no" moves that category into the selected profile's
# userdata tree while the other shared roots remain card-level resources.
sed 's/^share_bios=.*/share_bios=no/' "$MAP" > "$MAP.tmp"
mv "$MAP.tmp" "$MAP"
sh "$HELPER" apply "$CARD" "$PROGRAM" "$MAP" "$USERDATA" || fail "per-profile BIOS mapping failed"
[ -L "$CARD/Bios" ] || fail "per-profile BIOS alias was not created"
[ "$(readlink "$CARD/Bios")" = "$USERDATA/assets/bios" ] || fail "BIOS alias is not isolated in profile userdata"
[ -d "$USERDATA/assets/bios" ] || fail "per-profile BIOS directory was not created"
sh "$HELPER" cleanup "$CARD" || fail "per-profile BIOS mapping cleanup failed"
[ ! -L "$CARD/Bios" ] || fail "per-profile BIOS alias survived cleanup"
[ -d "$CARD/Bios" ] || fail "shared BIOS root was not restored after cleanup"
[ -f "$CARD/Games/FC/test.rom" ] || fail "per-profile asset cleanup affected shared Games"

sed 's/^games_target=.*/games_target=Games/' "$MAP" > "$MAP.tmp"
mv "$MAP.tmp" "$MAP"
mkdir -p "$CARD/Roms" "$CARD/ROMs" "$CARD/roms"
: > "$CARD/Roms/.keep"
: > "$CARD/ROMs/.keep"
: > "$CARD/roms/.keep"
sh "$HELPER" apply "$CARD" "$PROGRAM" "$MAP" "$USERDATA" || fail "Games-target compatibility apply failed"
for alias in Roms ROMs roms; do
  [ -L "$CARD/$alias" ] || fail "legacy ROM alias missing for games_target=Games: $alias"
  [ "$(readlink "$CARD/$alias")" = "$CARD/Games" ] || fail "$alias does not point to canonical Games"
  [ -f "$CARD/$alias/FC/test.rom" ] || fail "$alias cannot see the shared Games library"
done
sh "$HELPER" cleanup "$CARD" || fail "Games-target compatibility cleanup failed"
for alias in Roms ROMs roms; do
  [ ! -L "$CARD/$alias" ] || fail "temporary legacy ROM alias survived cleanup: $alias"
done

# A legacy frontend may live directly at the selected card root (for example,
# a root-installed NextUI layout). That is inside the card and must still get
# the ROM aliases; it must not be rejected as an external program path.
ROOT_CARD=$TMP/root-card
mkdir -p "$ROOT_CARD/.system/h700/cores" "$ROOT_CARD/Tools" \
  "$ROOT_CARD/Games/FC" "$ROOT_CARD/.baseos/userdata"
printf '%s\\n' "root-layout-rom" > "$ROOT_CARD/Games/FC/root.rom"
sh "$HELPER" scan "$ROOT_CARD" NextUIRoot "$ROOT_CARD" || fail "root-layout path-map scan failed"
ROOT_MAP=$ROOT_CARD/.baseos/frontend-paths/NextUIRoot.conf
sh "$HELPER" apply "$ROOT_CARD" "$ROOT_CARD" "$ROOT_MAP" "$ROOT_CARD/.baseos/userdata" || \
  fail "root-installed frontend path-map apply failed"
[ -L "$ROOT_CARD/Roms" ] || fail "root-installed frontend did not get the Roms alias"
[ "$(readlink "$ROOT_CARD/Roms")" = "$ROOT_CARD/Games" ] || fail "root-layout Roms alias does not target Games"
[ -f "$ROOT_CARD/Roms/FC/root.rom" ] || fail "root-layout Roms alias cannot see shared Games"
sh "$HELPER" cleanup "$ROOT_CARD" || fail "root-layout path-map cleanup failed"
[ ! -L "$ROOT_CARD/Roms" ] || fail "root-layout temporary Roms alias survived cleanup"
[ -f "$ROOT_CARD/Games/FC/root.rom" ] || fail "root-layout cleanup modified shared Games"

# Simulate an exFAT card: symlink creation fails, so BaseOS must fall
# back to a bind-mounted alias. The fake mount command uses a symlink only as
# a test stand-in for the kernel mount operation.
FALLBACK_CARD=$TMP/fallback-card
FAKE_BIN=$TMP/fake-bin
mkdir -p "$FALLBACK_CARD/.system/h700/cores" "$FALLBACK_CARD/Games/FC" \
  "$FALLBACK_CARD/Roms" "$FAKE_BIN"
printf '%s\\n' "fallback-rom" > "$FALLBACK_CARD/Games/FC/fallback.rom"
sh "$HELPER" scan "$FALLBACK_CARD" NextUIExfat "$FALLBACK_CARD" || \
  fail "exFAT fallback path-map scan failed"
FALLBACK_MAP=$FALLBACK_CARD/.baseos/frontend-paths/NextUIExfat.conf
cat > "$FAKE_BIN/ln" <<'EOF'
#!/bin/sh
if [ "${1:-}" = "-s" ]; then
  echo "ln: symbolic links not supported by test filesystem" >&2
  exit 1
fi
exec /bin/ln "$@"
EOF
cat > "$FAKE_BIN/mount" <<'EOF'
#!/bin/sh
if [ "${1:-}" = "--bind" ]; then
  source=$2
  target=$3
  rmdir "$target" 2>/dev/null || exit 1
  /bin/ln -s "$source" "$target"
  exit $?
fi
exec /bin/mount "$@"
EOF
chmod +x "$FAKE_BIN/ln" "$FAKE_BIN/mount"
# The production helper deliberately resets PATH; create a test-only copy
# that routes only the link and bind-mount operations through our test doubles.
FALLBACK_HELPER=$TMP/baseos-frontend-paths-fallback
sed -e "s#ln -s #$FAKE_BIN/ln -s #g" \
    -e "s#mount --bind #$FAKE_BIN/mount --bind #g" \
  "$HELPER" > "$FALLBACK_HELPER"
chmod +x "$FALLBACK_HELPER"
sh "$FALLBACK_HELPER" apply "$FALLBACK_CARD" "$FALLBACK_CARD" "$FALLBACK_MAP" || \
  fail "exFAT bind-mount fallback apply failed"
[ -L "$FALLBACK_CARD/Roms" ] || fail "exFAT fallback did not activate the ROM alias"
[ "$(readlink "$FALLBACK_CARD/Roms")" = "$FALLBACK_CARD/Games" ] || \
  fail "exFAT fallback ROM alias points to the wrong directory"
grep -F -q "B|$FALLBACK_CARD/Roms|$FALLBACK_CARD/Games" \
  "$FALLBACK_CARD/.baseos/frontend-paths/active" || \
  fail "exFAT fallback did not record bind-alias cleanup state"
# Simulate an interrupted/unmounted alias: cleanup must remove only the empty
# mountpoint left by the recorded bind alias and preserve the canonical ROM.
rm -f "$FALLBACK_CARD/Roms"
mkdir "$FALLBACK_CARD/Roms"
sh "$HELPER" cleanup "$FALLBACK_CARD" || fail "exFAT fallback stale-alias cleanup failed"
[ ! -e "$FALLBACK_CARD/Roms" ] || fail "exFAT fallback cleanup left an empty mountpoint"
[ -f "$FALLBACK_CARD/Games/FC/fallback.rom" ] || \
  fail "exFAT fallback cleanup modified canonical Games data"

# A conventional Config/ directory is profile-private for any frontend;
# it is not inferred from a particular binary or frontend name.
PROFILE_PROGRAM=$CARD/Frontends/profile-app
PROFILE_INSTANCE=$CARD/.baseos/instances/profile-app--default
PROFILE_USERDATA=$PROFILE_INSTANCE/userdata
mkdir -p "$PROFILE_PROGRAM/Config" "$PROFILE_INSTANCE/config" "$PROFILE_USERDATA"
: > "$PROFILE_PROGRAM/Config/favorites.txt"
: > "$PROFILE_PROGRAM/Config/recents.txt"
sh "$HELPER" scan "$CARD" profile-app "$PROFILE_PROGRAM" || fail "generic Config layout path-map scan failed"
PROFILE_MAP=$CARD/.baseos/frontend-paths/profile-app.conf
grep -qx 'config_target=Config' "$PROFILE_MAP" || fail "generic Config target was not detected"
sh "$HELPER" apply "$CARD" "$PROFILE_PROGRAM" "$PROFILE_MAP" "$PROFILE_USERDATA" "$PROFILE_INSTANCE" || \
  fail "generic per-profile Config mapping failed"
[ -L "$CARD/Config" ] || fail "Config directory was not redirected to the profile"
[ "$(readlink "$CARD/Config")" = "$PROFILE_INSTANCE/frontend-config" ] || fail "Config does not point to profile-private frontend config"
[ -L "$CARD/.userdata" ] || fail "userdata alias was not created"
[ "$(readlink "$CARD/.userdata")" = "$PROFILE_USERDATA" ] || fail "userdata alias is not profile-private"
sh "$HELPER" cleanup "$CARD" || fail "generic per-profile Config cleanup failed"
[ ! -L "$CARD/Config" ] || fail "Config alias survived cleanup"
[ ! -L "$CARD/.userdata" ] || fail "userdata alias survived cleanup"
[ -f "$PROFILE_PROGRAM/Config/favorites.txt" ] || fail "path-map modified original frontend files"


# A frontend-bundled overlays/ directory is private by default and remains
# the source of truth. The legacy card-root path resolves to that directory.
PRIVATE_CARD=$TMP/private-overlay-card
PRIVATE_PROGRAM=$PRIVATE_CARD/Frontends/LEI-V4
PRIVATE_INSTANCE=$PRIVATE_CARD/.baseos/instances/lei-v4--default
PRIVATE_USERDATA=$PRIVATE_INSTANCE/userdata
mkdir -p "$PRIVATE_PROGRAM/overlays" "$PRIVATE_USERDATA"
printf '%s\\n' "lei-mask" > "$PRIVATE_PROGRAM/overlays/mask.png"
sh "$HELPER" scan "$PRIVATE_CARD" lei-v4 "$PRIVATE_PROGRAM" || fail "private overlays path-map scan failed"
PRIVATE_MAP=$PRIVATE_CARD/.baseos/frontend-paths/lei-v4.conf
grep -qx 'overlays_target=overlays' "$PRIVATE_MAP" || fail "private overlays legacy target missing"
grep -qx 'share_overlays=no' "$PRIVATE_MAP" || fail "bundled overlays were not made private by default"
sh "$HELPER" apply "$PRIVATE_CARD" "$PRIVATE_PROGRAM" "$PRIVATE_MAP" "$PRIVATE_USERDATA" "$PRIVATE_INSTANCE" || \
  fail "private overlays mapping failed"
[ -L "$PRIVATE_CARD/overlays" ] || fail "card-root overlays alias missing"
[ "$(readlink "$PRIVATE_CARD/overlays")" = "$PRIVATE_PROGRAM/overlays" ] || \
  fail "card-root overlays alias does not point to the frontend's bundled overlays"
[ -f "$PRIVATE_CARD/overlays/mask.png" ] || fail "frontend bundled mask is not visible at the legacy path"
sh "$HELPER" cleanup "$PRIVATE_CARD" || fail "private overlays cleanup failed"
[ ! -L "$PRIVATE_CARD/overlays" ] || fail "private overlays alias survived cleanup"
[ -f "$PRIVATE_PROGRAM/overlays/mask.png" ] || fail "private overlays cleanup modified frontend assets"

# Arbitrary frontend-private directories (including nested contents and
# names containing spaces) are mapped automatically without a per-name rule.
mkdir -p "$PRIVATE_PROGRAM/Artwork Cache/themes/default" "$PRIVATE_PROGRAM/runtime-data/profiles"
printf '%s\\n' "theme" > "$PRIVATE_PROGRAM/Artwork Cache/themes/default/theme.cfg"
printf '%s\\n' "profile" > "$PRIVATE_PROGRAM/runtime-data/profiles/default.ini"
sh "$HELPER" scan "$PRIVATE_CARD" lei-v4 "$PRIVATE_PROGRAM" || fail "generic private-directory scan failed"
sh "$HELPER" apply "$PRIVATE_CARD" "$PRIVATE_PROGRAM" "$PRIVATE_MAP" "$PRIVATE_USERDATA" "$PRIVATE_INSTANCE" || fail "generic private-directory mapping failed"
[ -L "$PRIVATE_CARD/Artwork Cache" ] || fail "arbitrary private directory with spaces was not mapped"
[ "$(readlink "$PRIVATE_CARD/Artwork Cache")" = "$PRIVATE_PROGRAM/Artwork Cache" ] || fail "private directory points outside its frontend bundle"
[ -f "$PRIVATE_CARD/Artwork Cache/themes/default/theme.cfg" ] || fail "nested private content is not visible through the alias"
[ -L "$PRIVATE_CARD/runtime-data" ] || fail "arbitrary runtime-data directory was not mapped"
sh "$HELPER" cleanup "$PRIVATE_CARD" || fail "generic private-directory cleanup failed"
[ ! -L "$PRIVATE_CARD/Artwork Cache" ] || fail "generic private alias survived cleanup"
[ ! -L "$PRIVATE_CARD/runtime-data" ] || fail "generic runtime-data alias survived cleanup"
[ -f "$PRIVATE_PROGRAM/Artwork Cache/themes/default/theme.cfg" ] || fail "generic private cleanup modified original frontend data"
[ -f "$PRIVATE_PROGRAM/runtime-data/profiles/default.ini" ] || fail "generic cleanup deleted nested frontend data"

# Per-frontend config can map a differently named private directory
# onto a canonical shared root without changing the frontend package.
mkdir -p "$PRIVATE_PROGRAM/media/overlay-packs" "$PRIVATE_CARD/Overlays"
printf '%s\n' "frontend-media" > "$PRIVATE_PROGRAM/media/overlay-packs/custom.png"
printf '%s\n' "shared-existing" > "$PRIVATE_CARD/Overlays/existing.png"
printf '%s\n' 'shared_map=media:Overlays' >> "$PRIVATE_MAP"
sh "$HELPER" apply "$PRIVATE_CARD" "$PRIVATE_PROGRAM" "$PRIVATE_MAP" "$PRIVATE_USERDATA" "$PRIVATE_INSTANCE" || \
  fail "custom private-to-shared mapping failed"
[ -L "$PRIVATE_CARD/media" ] || fail "custom shared alias was not created"
[ "$(readlink "$PRIVATE_CARD/media")" = "$PRIVATE_CARD/Overlays" ] || \
  fail "custom shared alias points to the wrong canonical directory"
[ -f "$PRIVATE_CARD/media/existing.png" ] || fail "custom alias cannot see existing shared data"
sh "$HELPER" cleanup "$PRIVATE_CARD" || fail "custom shared mapping cleanup failed"
[ ! -L "$PRIVATE_CARD/media" ] || fail "custom shared alias survived cleanup"
[ -f "$PRIVATE_PROGRAM/media/overlay-packs/custom.png" ] || \
  fail "custom shared mapping cleanup modified original frontend data"
[ -f "$PRIVATE_CARD/Overlays/existing.png" ] || \
  fail "custom shared mapping cleanup modified shared data"

# Bundled Saves/ and nested System/Cheats/ inside another installed frontend
# (including names with parentheses like RG34XXSP-LEI-V4(PORTS)) are seeded
# once without overwriting existing shared files or deleting originals.
SEED_CARD=$TMP/seed-card
LEI_PKG="$SEED_CARD/Frontends/RG34XXSP-LEI-V4(PORTS)"
LINK_PKG="$SEED_CARD/Frontends/linkslot"
mkdir -p "$LEI_PKG/Saves/GB" "$LEI_PKG/Saves/GBA" "$LEI_PKG/Saves/GBC" \
  "$LEI_PKG/System/Cheats/GBA/gpsp" "$LEI_PKG/System/Cheats/GBA/mgba" "$LINK_PKG/Config" \
  "$SEED_CARD/Saves/GBA" "$SEED_CARD/.baseos/userdata/linkslot" "$SEED_CARD/.baseos/userdata/lei"
printf '%s\n' "lei-gb-silver" > "$LEI_PKG/Saves/GB/silver.sav"
printf '%s\n' "lei-pokemon" > "$LEI_PKG/Saves/GBA/pokemon.sav"
printf '%s\n' "lei-old-zelda" > "$LEI_PKG/Saves/GBA/zelda.sav"
printf '%s\n' "lei-gbc-gold" > "$LEI_PKG/Saves/GBC/gold.sav"
printf '%s\n' "shared-new-zelda" > "$SEED_CARD/Saves/GBA/zelda.sav"
printf '%s\n' "cheat-001" > "$LEI_PKG/System/Cheats/001.cht"
printf '%s\n' "cheat-gpsp" > "$LEI_PKG/System/Cheats/GBA/gpsp/srwj.cht"
printf '%s\n' "cheat-mgba" > "$LEI_PKG/System/Cheats/GBA/mgba/srwj.cht"

sh "$HELPER" scan "$SEED_CARD" linkslot "$LINK_PKG" || fail "linkslot scan failed"
LINK_MAP=$SEED_CARD/.baseos/frontend-paths/linkslot.conf
sh "$HELPER" apply "$SEED_CARD" "$LINK_PKG" "$LINK_MAP" "$SEED_CARD/.baseos/userdata/linkslot" || \
  fail "linkslot apply failed"
[ "$(cat "$SEED_CARD/Saves/GBA/pokemon.sav")" = "lei-pokemon" ] || \
  fail "bundled Saves from another frontend were not seeded into shared Saves"
[ "$(cat "$SEED_CARD/Saves/GBA/zelda.sav")" = "shared-new-zelda" ] || \
  fail "seeding overwrote an existing shared save file"
[ "$(cat "$SEED_CARD/Saves/GB/silver.sav")" = "lei-gb-silver" ] || \
  fail "GB save was not seeded into Saves/GB"
[ "$(cat "$SEED_CARD/Saves/GBC/gold.sav")" = "lei-gbc-gold" ] || \
  fail "GBC save was not seeded into Saves/GBC"
[ ! -e "$SEED_CARD/Saves/GB/GBA" ] || fail "sibling Saves/GBA nested incorrectly under Saves/GB"
[ ! -e "$SEED_CARD/Saves/GB/GBC" ] || fail "sibling Saves/GBC nested incorrectly under Saves/GB"
[ "$(cat "$SEED_CARD/Cheats/001.cht")" = "cheat-001" ] || \
  fail "bundled System/Cheats were not seeded into shared Cheats"
[ "$(cat "$SEED_CARD/Cheats/GBA/gpsp/srwj.cht")" = "cheat-gpsp" ] || \
  fail "gpsp cheat was not seeded into Cheats/GBA/gpsp"
[ "$(cat "$SEED_CARD/Cheats/GBA/mgba/srwj.cht")" = "cheat-mgba" ] || \
  fail "mgba cheat was not seeded into Cheats/GBA/mgba"
[ ! -e "$SEED_CARD/Cheats/GBA/gpsp/mgba" ] || fail "sibling Cheats/GBA/mgba nested incorrectly under gpsp"
[ -f "$LEI_PKG/Saves/GBA/pokemon.sav" ] || fail "seeding deleted original bundled save"
[ -f "$LEI_PKG/System/Cheats/001.cht" ] || fail "seeding deleted original bundled cheat"
sh "$HELPER" cleanup "$SEED_CARD" || fail "linkslot cleanup failed"

# Stamp prevents re-copying on subsequent boots.
rm -f "$SEED_CARD/Saves/GBA/pokemon.sav"
sh "$HELPER" apply "$SEED_CARD" "$LINK_PKG" "$LINK_MAP" "$SEED_CARD/.baseos/userdata/linkslot" || \
  fail "repeat linkslot apply failed"
[ ! -e "$SEED_CARD/Saves/GBA/pokemon.sav" ] || fail "seed stamp did not prevent repeat copy"
sh "$HELPER" cleanup "$SEED_CARD" || fail "repeat linkslot cleanup failed"

# Activating a frontend with bundled Saves/ and System/Cheats/ binds both
# onto the shared roots using M| entries ordered after B|.../System.
BIND_LOG=$TMP/nested-bind.log
cat > "$FAKE_BIN/mount-record" <<EOF_MOUNT
#!/bin/sh
if [ "\${1:-}" = "--bind" ]; then
  printf '%s -> %s\n' "\$2" "\$3" >> "$BIND_LOG"
  exit 0
fi
exec /bin/mount "\$@"
EOF_MOUNT
chmod +x "$FAKE_BIN/mount-record"
NESTED_HELPER=$TMP/baseos-frontend-paths-nested
sed -e "s#ln -s #$FAKE_BIN/ln -s #g" \
    -e "s#mount --bind #$FAKE_BIN/mount-record --bind #g" \
  "$HELPER" > "$NESTED_HELPER"
chmod +x "$NESTED_HELPER"

sh "$HELPER" scan "$SEED_CARD" lei-ports "$LEI_PKG" || fail "lei-ports scan failed"
LEI_MAP=$SEED_CARD/.baseos/frontend-paths/lei-ports.conf
: > "$BIND_LOG"
sh "$NESTED_HELPER" apply "$SEED_CARD" "$LEI_PKG" "$LEI_MAP" "$SEED_CARD/.baseos/userdata/lei" || \
  fail "lei-ports nested bind apply failed"
grep -F -q "M|$LEI_PKG/Saves|$SEED_CARD/Saves" "$SEED_CARD/.baseos/frontend-paths/active" || \
  fail "bundled Saves nested mount was not recorded"
grep -F -q "M|$LEI_PKG/System/Cheats|$SEED_CARD/Cheats" "$SEED_CARD/.baseos/frontend-paths/active" || \
  fail "bundled System/Cheats nested mount was not recorded"
sys_line=$(grep -n -F "B|$SEED_CARD/System|$LEI_PKG/System" "$SEED_CARD/.baseos/frontend-paths/active" | cut -d: -f1)
cheat_line=$(grep -n -F "M|$LEI_PKG/System/Cheats|$SEED_CARD/Cheats" "$SEED_CARD/.baseos/frontend-paths/active" | cut -d: -f1)
[ -n "$sys_line" ] && [ -n "$cheat_line" ] && [ "$cheat_line" -gt "$sys_line" ] || \
  fail "nested System/Cheats mount was not ordered after System bind mount for LIFO cleanup"
sh "$HELPER" cleanup "$SEED_CARD" || fail "lei-ports cleanup failed"

# Respect share_cheats=no: nested System/Cheats binds to profile-private cheats.
sed 's/^share_cheats=.*/share_cheats=no/' "$LEI_MAP" > "$LEI_MAP.tmp"
mv "$LEI_MAP.tmp" "$LEI_MAP"
sh "$NESTED_HELPER" apply "$SEED_CARD" "$LEI_PKG" "$LEI_MAP" "$SEED_CARD/.baseos/userdata/lei" || \
  fail "lei-ports private cheats apply failed"
grep -F -q "M|$LEI_PKG/System/Cheats|$SEED_CARD/.baseos/userdata/lei/assets/cheats" \
  "$SEED_CARD/.baseos/frontend-paths/active" || \
  fail "share_cheats=no did not isolate nested System/Cheats to profile userdata"
sh "$HELPER" cleanup "$SEED_CARD" || fail "lei-ports private cheats cleanup failed"

# Nested shared_map=System/CustomCheats:Cheats is accepted and seeded.
mkdir -p "$LEI_PKG/System/CustomCheats"
printf '%s\n' "custom-cht" > "$LEI_PKG/System/CustomCheats/custom.cht"
printf '%s\n' 'shared_map=System/CustomCheats:Cheats' >> "$LEI_MAP"
sh "$NESTED_HELPER" apply "$SEED_CARD" "$LEI_PKG" "$LEI_MAP" "$SEED_CARD/.baseos/userdata/lei" || \
  fail "nested shared_map apply failed"
[ "$(cat "$SEED_CARD/Cheats/custom.cht")" = "custom-cht" ] || \
  fail "nested shared_map did not seed files into shared Cheats"
grep -F -q "M|$LEI_PKG/System/CustomCheats|$SEED_CARD/Cheats" \
  "$SEED_CARD/.baseos/frontend-paths/active" || \
  fail "nested shared_map did not record M| bind mount"
sh "$HELPER" cleanup "$SEED_CARD" || fail "nested shared_map cleanup failed"

echo "PASS: BaseOS path maps share frontend cores and preserve legacy ROM paths"
