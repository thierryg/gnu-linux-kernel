#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# gpiosim.sh - create/remove a simulated GPIO chip with gpio-sim (configfs),
# and drive its input lines from "outside" through the sysfs "pull" files.
#
#   gpiosim.sh create NAME LABEL NLINES   prints the gpiochip and device names
#   gpiosim.sh pull NAME LINE up|down
#   gpiosim.sh destroy NAME
set -eu
CFS=/sys/kernel/config
[ -d $CFS/gpio-sim ] || {
    modprobe gpio-sim
    mountpoint -q $CFS || mount -t configfs none $CFS
}
G=$CFS/gpio-sim/$2
case $1 in
create)
    mkdir "$G" "$G/bank0"
    echo "$4" > "$G/bank0/num_lines"
    echo "$3" > "$G/bank0/label"
    echo 1 > "$G/live"          # the platform device appears now
    echo "chip $(cat "$G/bank0/chip_name") on device $(cat "$G/dev_name")," \
         "label $3, $4 lines"
    ;;
pull)
    chip=/sys/devices/platform/$(cat "$G/dev_name")/$(cat "$G/bank0/chip_name")
    echo "pull-$4" > "$chip/sim_gpio$3/pull"
    ;;
destroy)
    echo 0 > "$G/live"
    rmdir "$G/bank0" "$G"
    ;;
esac
