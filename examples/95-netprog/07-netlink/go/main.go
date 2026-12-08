// SPDX-License-Identifier: BSD-3-Clause

// nlroute - rtnetlink in Go with the syscall package only.
//
//	nlroute dump | addaddr IFNAME ADDR/LEN | monitor N
//
// syscall.NetlinkRIB does a whole dump (socket, bind, send, recv until
// NLMSG_DONE); ParseNetlinkMessage and ParseNetlinkRouteAttr split the
// answer. Requests that change something are built by hand: the structures
// (NlMsghdr, IfAddrmsg, RtAttr) are in syscall, the encoding is ours.
// Bigger programs use github.com/vishvananda/netlink or mdlayher/netlink.
package main

import (
	"encoding/binary"
	"fmt"
	"net"
	"os"
	"strconv"
	"syscall"
	"unsafe"
)

func show(m *syscall.NetlinkMessage) {
	attrs, _ := syscall.ParseNetlinkRouteAttr(m)
	switch m.Header.Type {
	case syscall.RTM_NEWLINK, syscall.RTM_DELLINK:
		ifi := (*syscall.IfInfomsg)(unsafe.Pointer(&m.Data[0]))
		name, mtu := "?", uint32(0)
		for _, a := range attrs {
			switch a.Attr.Type {
			case syscall.IFLA_IFNAME:
				name = string(a.Value[:len(a.Value)-1]) // drop the NUL
			case syscall.IFLA_MTU:
				mtu = binary.NativeEndian.Uint32(a.Value)
			}
		}
		state := "DOWN"
		if ifi.Flags&syscall.IFF_UP != 0 {
			state = "UP"
		}
		kind := "link"
		if m.Header.Type == syscall.RTM_DELLINK {
			kind = "dellink"
		}
		fmt.Printf("go %s %d: %s mtu %d %s\n", kind, ifi.Index, name, mtu, state)
	case syscall.RTM_NEWADDR, syscall.RTM_DELADDR:
		ifa := (*syscall.IfAddrmsg)(unsafe.Pointer(&m.Data[0]))
		for _, a := range attrs {
			if a.Attr.Type == syscall.IFA_ADDRESS {
				ifn, _ := net.InterfaceByIndex(int(ifa.Index))
				name := "?"
				if ifn != nil {
					name = ifn.Name
				}
				fmt.Printf("go addr %d (%s): %v/%d\n", ifa.Index, name,
					net.IP(a.Value), ifa.Prefixlen)
			}
		}
	}
}

func dump() error {
	for _, t := range []int{syscall.RTM_GETLINK, syscall.RTM_GETADDR} {
		b, err := syscall.NetlinkRIB(t, syscall.AF_UNSPEC)
		if err != nil {
			return err
		}
		msgs, err := syscall.ParseNetlinkMessage(b)
		if err != nil {
			return err
		}
		for i := range msgs {
			show(&msgs[i])
		}
	}
	return nil
}

// append one attribute: rtattr header + value, padded to 4 bytes
func attr(b []byte, typ uint16, val []byte) []byte {
	h := syscall.RtAttr{Len: uint16(syscall.SizeofRtAttr + len(val)), Type: typ}
	b = append(b, (*[syscall.SizeofRtAttr]byte)(unsafe.Pointer(&h))[:]...)
	b = append(b, val...)
	for len(b)%4 != 0 {
		b = append(b, 0)
	}
	return b
}

func addaddr(ifname, cidr string) error {
	ip, ipnet, err := net.ParseCIDR(cidr)
	if err != nil {
		return err
	}
	ifi, err := net.InterfaceByName(ifname)
	if err != nil {
		return err
	}
	plen, _ := ipnet.Mask.Size()
	ifa := syscall.IfAddrmsg{Family: syscall.AF_INET, Prefixlen: uint8(plen),
		Index: uint32(ifi.Index)}
	body := (*[syscall.SizeofIfAddrmsg]byte)(unsafe.Pointer(&ifa))[:]
	body = attr(body, syscall.IFA_LOCAL, ip.To4())
	body = attr(body, syscall.IFA_ADDRESS, ip.To4())
	h := syscall.NlMsghdr{Len: uint32(syscall.NLMSG_HDRLEN + len(body)),
		Type: syscall.RTM_NEWADDR, Seq: 1, Flags: syscall.NLM_F_REQUEST |
			syscall.NLM_F_ACK | syscall.NLM_F_CREATE | syscall.NLM_F_EXCL}
	msg := append((*[syscall.NLMSG_HDRLEN]byte)(unsafe.Pointer(&h))[:], body...)

	fd, err := syscall.Socket(syscall.AF_NETLINK,
		syscall.SOCK_RAW|syscall.SOCK_CLOEXEC, syscall.NETLINK_ROUTE)
	if err != nil {
		return err
	}
	defer syscall.Close(fd)
	kernel := &syscall.SockaddrNetlink{Family: syscall.AF_NETLINK} // pid 0 = kernel
	if err := syscall.Sendto(fd, msg, 0, kernel); err != nil {
		return err
	}
	buf := make([]byte, 4096)
	n, _, err := syscall.Recvfrom(fd, buf, 0)
	if err != nil {
		return err
	}
	msgs, _ := syscall.ParseNetlinkMessage(buf[:n])
	if len(msgs) > 0 && msgs[0].Header.Type == syscall.NLMSG_ERROR {
		errno := -int32(binary.NativeEndian.Uint32(msgs[0].Data[:4]))
		if errno != 0 { // main prints the error and exits with status 1
			return fmt.Errorf("RTM_NEWADDR %s on %s (index %d): %w", cidr,
				ifname, ifi.Index, syscall.Errno(errno))
		}
		fmt.Printf("go RTM_NEWADDR %s on %s (index %d): ACK\n", cidr, ifname,
			ifi.Index)
	}
	return nil
}

func monitor(n int) error {
	fd, err := syscall.Socket(syscall.AF_NETLINK,
		syscall.SOCK_RAW|syscall.SOCK_CLOEXEC, syscall.NETLINK_ROUTE)
	if err != nil {
		return err
	}
	defer syscall.Close(fd)
	// RTMGRP_LINK | RTMGRP_IPV4_IFADDR: the group bitmask of bind(); the
	// syscall package has the RTNLGRP_* numbers but not these masks
	const rtmgrpLink, rtmgrpIPv4Ifaddr = 0x1, 0x10
	sa := &syscall.SockaddrNetlink{Family: syscall.AF_NETLINK,
		Groups: rtmgrpLink | rtmgrpIPv4Ifaddr}
	if err := syscall.Bind(fd, sa); err != nil {
		return err
	}
	fmt.Printf("go monitor: waiting for %d events\n", n)
	buf := make([]byte, 16384)
	for n > 0 {
		r, _, err := syscall.Recvfrom(fd, buf, 0)
		if err != nil {
			return err
		}
		msgs, _ := syscall.ParseNetlinkMessage(buf[:r])
		for i := 0; i < len(msgs) && n > 0; i++ {
			show(&msgs[i])
			n--
		}
	}
	return nil
}

func main() {
	a := os.Args[1:]
	var err error
	switch {
	case len(a) == 1 && a[0] == "dump":
		err = dump()
	case len(a) == 3 && a[0] == "addaddr":
		err = addaddr(a[1], a[2])
	case len(a) == 2 && a[0] == "monitor":
		n, _ := strconv.Atoi(a[1])
		err = monitor(n)
	default:
		err = fmt.Errorf("usage: nlroute dump | addaddr IFNAME ADDR/LEN | " +
			"monitor N")
	}
	if err != nil {
		fmt.Fprintln(os.Stderr, "go:", err)
		os.Exit(1)
	}
}
