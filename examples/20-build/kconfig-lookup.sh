#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# kconfig-lookup.sh SRCTREE CONFIGFILE SYMBOL... - where is a Kconfig symbol
# defined, what does its entry say, what is its value, who selects or implies
# it, and which Makefiles use it (the questions menuconfig's "/" search
# answers, from the shell).
set -eu
src=$1 config=$2; shift 2
cd "$src"
for sym in "$@"; do
	echo "=== $sym"
	kc="--include=Kconfig*"
	def=$(grep -rnE "^[[:space:]]*(menu)?config $sym\$" "$kc" . | head -n 1)
	if [ -z "$def" ]; then echo "not defined"; continue; fi
	file=${def%%:*}; line=$(echo "$def" | cut -d: -f2)
	echo "defined in: ${file#./}:$line"
	# The entry: from its "config" line to the next top-level keyword.
	kw='(config|menuconfig|choice|endchoice|menu|endmenu|if|endif|source|comment)'
	awk -v n="$line" -v kw="^[[:space:]]*$kw([[:space:]]|\$)" \
		'NR == n { p = 1; print; next }
		p && $0 ~ kw { exit }
		p && /^(endif|endmenu|endchoice)/ { exit }
		p { print }' "$file" | sed -e '/^[[:space:]]*$/d' -e 's/^/    /' | head -n 14
	printf 'value in %s: ' "$(basename "$config")"
	grep -E "^(# )?CONFIG_${sym}[= ]" "$config" ||
		echo "(not in file: invisible or unset)"
	sel=$(grep -rnE "^[[:space:]]*select $sym([[:space:]]|\$)" "$kc" . | wc -l)
	imp=$(grep -rnE "^[[:space:]]*imply $sym([[:space:]]|\$)" "$kc" . | wc -l)
	echo "selected by $sel entries, implied by $imp entries"
	grep -rnE "^[[:space:]]*(select|imply) $sym([[:space:]]|\$)" "$kc" . |
		head -n 3 | while IFS=: read -r f l _; do
			awk -v n="$l" 'NR <= n && /^[[:space:]]*(menu)?config / { c = $2 }
				NR == n { print c; exit }' "$f" | sed "s|^|    $f:$l: by |; s|\./||"
		done
	echo "Makefile/Kbuild lines using CONFIG_$sym:"
	grep -rn "CONFIG_$sym)" --include=Makefile --include=Kbuild . | head -n 3 |
		sed 's|^\./|    |'
done
