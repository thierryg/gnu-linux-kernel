#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# in-vm.sh TOPIC - run one topic script inside the lab VM (as root), then
# remove the namespaces it created. Called by run.sh through lab/vm.sh.
D=/work/examples/95-netprog
. "$D/scripts/lib.sh"
ip link set lo up
printf 'kernel %s, %s CPU(s)\n' "$(uname -r)" "$(nproc)"
. "$D/scripts/$1.sh"
cleanup
