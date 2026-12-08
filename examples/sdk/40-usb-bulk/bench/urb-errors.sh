#!/bin/sh
# SPDX-License-Identifier: BSD-3-Clause
# urb-errors.sh - decode the status field of usbmon text lines (or a number):
# the URB status codes every USB driver must handle in its completion handler
# (Documentation/driver-api/usb/error-codes.rst).
#   urb-errors.sh -104        urb-errors.sh < /tmp/usbmon.txt
set -eu
decode() {
	case $1 in
	0) echo "0 success" ;;
	-2) echo "-2 ENOENT: usb_kill_urb() (synchronous unlink)" ;;
	-104) echo "-104 ECONNRESET: usb_unlink_urb() (asynchronous unlink)" ;;
	-108) echo "-108 ESHUTDOWN: device removed or host controller stopped" ;;
	-115) echo "-115 EINPROGRESS: URB still queued (usbmon submit line)" ;;
	-32) echo "-32 EPIPE: endpoint stalled (clear with usb_clear_halt())" ;;
	-71) echo "-71 EPROTO: bitstuff/no response/timeout at the protocol level" ;;
	-84) echo "-84 EILSEQ: CRC mismatch" ;;
	-62) echo "-62 ETIME: no response packet (device not answering)" ;;
	-75) echo "-75 EOVERFLOW: babble, more data than the buffer/maxpacket" ;;
	-121) echo "-121 EREMOTEIO: short packet with URB_SHORT_NOT_OK" ;;
	-18) echo "-18 EXDEV: isochronous transfer only partially completed" ;;
	-19) echo "-19 ENODEV: device removed (submit)" ;;
	*) echo "$1 (see errno -l)" ;;
	esac
}
if [ $# -gt 0 ]; then
	for s in "$@"; do decode "$s"; done
	exit 0
fi
# usbmon "u" format: tag time event address status ...; count C/E statuses
awk '$3 == "C" || $3 == "E" { split($5, s, ":"); n[s[1]]++ }
     END { for (k in n) print k, n[k] }' | sort -n | while read -r st cnt; do
	echo "$cnt x $(decode "$st")"
done
