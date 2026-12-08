#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# moddeps.sh - dependency tree of a module, read from modules.dep (what
# modprobe uses), plus the modules that depend on it; with -d, a Graphviz
# graph instead.
#
#   moddeps.sh [-d] MODULE [KERNEL_VERSION]
set -eu
dot=0
[ "${1:-}" = "-d" ] && { dot=1; shift; }
m=${1:?usage: moddeps.sh [-d] MODULE [KVER]}
kver=${2:-$(uname -r)}
dep=/lib/modules/$kver/modules.dep
name() { basename "$1" | sed 's/\.ko.*$//'; }

# modules.dep line: "path/a.ko: path/b.ko path/c.ko" (all transitive deps,
# in load order reversed); direct deps need the per-module "depends" field.
path=$(awk -F: -v m="$m" '{ n=$1; sub(/.*\//, "", n); sub(/\.ko.*/, "", n);
	gsub(/-/, "_", n); mm=m; gsub(/-/, "_", mm); if (n == mm) print $1 }' "$dep")
[ -n "$path" ] || { echo "$m: not in $dep" >&2; exit 1; }

direct() {
	modinfo -k "$kver" -F depends "$1" 2>/dev/null | tr ',' ' '
}

if [ $dot -eq 1 ]; then
	echo "digraph deps {"
	echo "  rankdir=LR; node [shape=box, fontname=\"DejaVu Sans\"];"
	todo=$m seen=""
	while [ -n "$todo" ]; do
		set -- $todo; cur=$1; shift; todo="$*"
		case " $seen " in *" $cur "*) continue ;; esac
		seen="$seen $cur"
		for d in $(direct "$cur"); do
			echo "  \"$cur\" -> \"$d\";"
			todo="$todo $d"
		done
	done
	echo "}"
	exit 0
fi

tree() {	# $1 module, $2 indent
	echo "$2$1"
	for d in $(direct "$1"); do
		tree "$d" "$2    "
	done
}
echo "== dependency tree of $m (modinfo depends, recursive)"
tree "$m" ""
echo "== modules.dep line (every module modprobe loads first)"
echo "$path:"
grep "^$path:" "$dep" | cut -d: -f2 | tr ' ' '\n' | grep . | sed 's/^/    /' || true
echo "== modules that depend on $m"
grep -E " ([^ ]*/)?$m\.ko[^ ]*( |$)" "$dep" | cut -d: -f1 | while read -r p; do
	echo "    $(name "$p")"
done
exit 0
