<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 43-usb-net: USB network driver (CDC ECM, raw usbcore + netdev)

`sdknet.c` binds the control interface of a CDC ECM device, claims its data
interface, parses the CDC functional descriptors (`cdc_parse_cdc_header()`),
reads the MAC address string, and registers `sdknetN`: an RX ring of bulk IN
URBs owning skbs, one TX URB per skb with queue flow control, an interrupt
URB for NETWORK_CONNECTION / SPEED_CHANGE notifications, the packet filter
class request from a work item, ethtool, suspend/resume.
Lab: configfs `ecm` gadget function (1209:0003) on dummy_hcd; the gadget's
`usb0` lives in netns `gad`; ping and iperf3 across.

Real hardware: a real ECM device is handled by `cdc_ether`; a vendor device
with its own framing is best written as a usbnet minidriver
(`struct driver_info` with `bind`, `rx_fixup`, `tx_fixup`, see asix, smsc95xx,
cdc_ncm). This template shows what usbnet does for you.
