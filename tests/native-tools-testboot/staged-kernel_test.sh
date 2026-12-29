#!/bin/sh
# SPDX-License-Identifier: BSD-2-Clause
# Sourced by native_tools_kit_test.sh with its fake bectl and clone.
kr=$T/clone/root
ks=$T/kernel
kh=$T/kernel.sha
kd=$kr/boot/kernel.test
mkdir "$ks" "$T/config-stub"
printf '#!/bin/sh\n[ "$1" = -x ] && cat "$2"\n' > "$T/config-stub/config"
chmod +x "$T/config-stub/config"
mkclone "$kr"
cp "$kr/boot/kernel/kernel.conf" "$ks/kernel"
echo module > "$ks/example.ko"
ln -s example.ko "$ks/alias.ko"
kernel_list() {
	for file in kernel example.ko alias.ko; do
		printf 'SHA256 (./kernel/%s) = %s\n' "$file" "$(sha256 -q "$1/$file")"
	done > "$kh"
}
kernel_make() {
	MB -m "$STAGE" -s "$SHAFILE" -o "$WORK/logs/native-tools-testboot" -k "$ks" "$@" > "$T/km" 2>&1
}
kernel_check() {
	env NVNT_TEST_PATH="$T/config-stub" GB10_TEST_HOOKS=1 NVNT_NO_GIT_CHECK=1 sh "$KIT/check-be.sh" -m "$kr" -U -s "$SHAFILE" "$@" > "$T/kc" 2>&1
}
kernel_bad() {
	reason=$1
	shift
	kernel_check "$@"
	grep '^FAIL' "$T/kc" | grep -Fq "$reason" && ok "named kernel rejects $reason" || no "named kernel missed $reason"
}
kernel_list "$ks"
if ! kernel_make && grep -q "needs -H" "$T/km"; then ok "kernel needs list"; else no "kernel needs list"; fi
echo change >> "$ks/example.ko"
if ! kernel_make -H "$kh" && grep -q 'kernel manifest mismatch' "$T/km"; then ok "kernel mismatch"; else no "kernel mismatch"; fi
echo module > "$ks/example.ko"
mkclone "$kr"
kernel_make -H "$kh" && [ ! -L "$kd/alias.ko" ] && cmp -s "$kd/kernel" "$ks/kernel" && cmp -s "$kr/boot/kernel/kernel.conf" "$ks/kernel" &&
    [ ! -e "$kr/boot/kernel/kernel" ] && ok "named kernel installed" || no "named kernel install $(tail -1 "$T/km")"
kernel_check -H "$kh"
grep -q '^ok .*kernel.test manifest' "$T/kc" && grep -q '^ok .*kernel kernel.test .*KDB_UNATTENDED=yes SW_WATCHDOG=yes' "$T/kc" && ok "named kernel verified" || no "named kernel verification"
kernel_bad 'kernel.test needs -H'
echo 'kernel="kernel"' > "$kr/boot/loader.conf.local"
kernel_bad 'select kernel.test' -H "$kh"
rm "$kr/boot/loader.conf.local"
# Keep the checker mutations independent of the builder result.
if [ ! -d "$kd" ]; then cp -R "$ks" "$kd"; echo 'kernel="kernel.test"' >> "$kr/boot/loader.conf"; fi
echo extra > "$kd/extra"
kernel_bad 'kernel manifest mismatch' -H "$kh"
rm "$kd/extra"
chmod u+w "$kd/example.ko"
echo changed >> "$kd/example.ko"
kernel_bad 'kernel manifest mismatch' -H "$kh"
cp "$ks/example.ko" "$kd/example.ko"
for option in KDB_UNATTENDED SW_WATCHDOG; do
	rm "$kd/kernel"
	sed "/$option/d" "$ks/kernel" > "$kd/kernel"
	kernel_list "$kd"
	kernel_bad "kernel requires $option" -H "$kh"
done
