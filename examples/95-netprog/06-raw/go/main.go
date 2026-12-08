// SPDX-License-Identifier: BSD-3-Clause

// raw - ICMP ping and an AF_PACKET sniffer in Go, standard library only.
//
//	raw ping raw|dgram HOST COUNT | sniff IFNAME COUNT
//
// ping raw: net.ListenPacket("ip4:icmp") is a SOCK_RAW socket; the net
// package strips the IPv4 header on read. ping dgram: the net package has
// no ping sockets (golang.org/x/net/icmp has, as "udp4"), so the socket is
// made with syscall.Socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP) and wrapped
// with net.FilePacketConn. sniff: AF_PACKET is not in the net package
// either: syscall.Socket, syscall.Bind(SockaddrLinklayer), syscall.Recvfrom.
package main

import (
	"encoding/binary"
	"fmt"
	"net"
	"os"
	"strconv"
	"syscall"
	"time"
)

func csum(b []byte) uint16 {
	var s uint32
	for i := 0; i+1 < len(b); i += 2 {
		s += uint32(binary.BigEndian.Uint16(b[i:]))
	}
	if len(b)%2 == 1 {
		s += uint32(b[len(b)-1]) << 8
	}
	s = s>>16 + s&0xffff
	s += s >> 16
	return ^uint16(s)
}

func ping(mode, host string, count int) error {
	var c net.PacketConn
	var err error
	if mode == "raw" {
		c, err = net.ListenPacket("ip4:icmp", "0.0.0.0")
	} else {
		fd, e := syscall.Socket(syscall.AF_INET,
			syscall.SOCK_DGRAM|syscall.SOCK_CLOEXEC, syscall.IPPROTO_ICMP)
		if e != nil {
			fmt.Printf("go ping dgram: socket: %v (uid %d, gid %d)\n", e,
				os.Getuid(), os.Getgid())
			return nil
		}
		f := os.NewFile(uintptr(fd), "icmp")
		c, err = net.FilePacketConn(f) // dup()s fd into the netpoller
		f.Close()
	}
	if err != nil {
		return err
	}
	defer c.Close()
	dst := &net.IPAddr{IP: net.ParseIP(host)}
	var to net.Addr = dst
	if mode != "raw" {
		to = &net.UDPAddr{IP: dst.IP} // FilePacketConn sees a datagram socket
	}
	id := os.Getpid() & 0xffff
	buf := make([]byte, 1500)
	for seq := 1; seq <= count; seq++ {
		m := make([]byte, 64)
		m[0] = 8 // echo request
		binary.BigEndian.PutUint16(m[4:], uint16(id))
		binary.BigEndian.PutUint16(m[6:], uint16(seq))
		copy(m[8:], "netprog ping payload")
		binary.BigEndian.PutUint16(m[2:], csum(m))
		t0 := time.Now()
		if _, err := c.WriteTo(m, to); err != nil {
			return err
		}
		c.SetReadDeadline(time.Now().Add(time.Second))
		for {
			n, _, err := c.ReadFrom(buf)
			if err != nil {
				fmt.Printf("go ping %s: seq %d: %v\n", mode, seq, err)
				break
			}
			rid := int(binary.BigEndian.Uint16(buf[4:]))
			if buf[0] != 0 || int(binary.BigEndian.Uint16(buf[6:])) != seq ||
				(mode == "raw" && rid != id) {
				continue
			}
			ms := float64(time.Since(t0).Microseconds()) / 1e3
			fmt.Printf("go ping %s: %d bytes from %s: id=%d seq=%d "+
				"time=%.3f ms\n", mode, n, host, rid, seq, ms)
			break
		}
	}
	return nil
}

func htons(v uint16) uint16 { return v<<8 | v>>8 }

func sniff(ifname string, count int) error {
	ifi, err := net.InterfaceByName(ifname)
	if err != nil {
		return err
	}
	fd, err := syscall.Socket(syscall.AF_PACKET,
		syscall.SOCK_RAW|syscall.SOCK_CLOEXEC, int(htons(syscall.ETH_P_ALL)))
	if err != nil {
		return err
	}
	defer syscall.Close(fd)
	sll := &syscall.SockaddrLinklayer{Protocol: htons(syscall.ETH_P_ALL),
		Ifindex: ifi.Index}
	if err := syscall.Bind(fd, sll); err != nil {
		return err
	}
	tv := syscall.Timeval{Sec: 3}
	syscall.SetsockoptTimeval(fd, syscall.SOL_SOCKET, syscall.SO_RCVTIMEO, &tv)
	f := make([]byte, 2048)
	kinds := []string{"in-host", "broadcast", "multicast", "other-host", "outgoing"}
	for i := 0; i < count; i++ {
		n, from, err := syscall.Recvfrom(fd, f, 0) // blocks an OS thread
		if err != nil || n < 14 {
			break
		}
		kind := kinds[from.(*syscall.SockaddrLinklayer).Pkttype%5]
		typ := binary.BigEndian.Uint16(f[12:])
		fmt.Printf("go %-10s %v > %v type 0x%04x len %d", kind,
			net.HardwareAddr(f[6:12]), net.HardwareAddr(f[0:6]), typ, n)
		if typ == syscall.ETH_P_IP {
			fmt.Printf(": IPv4 %v > %v proto %d ttl %d", net.IP(f[26:30]),
				net.IP(f[30:34]), f[23], f[22])
		}
		fmt.Println()
	}
	return nil
}

func main() {
	a := os.Args[1:]
	var err error
	switch {
	case len(a) == 4 && a[0] == "ping":
		n, _ := strconv.Atoi(a[3])
		err = ping(a[1], a[2], n)
	case len(a) == 3 && a[0] == "sniff":
		n, _ := strconv.Atoi(a[2])
		err = sniff(a[1], n)
	default:
		err = fmt.Errorf("usage: raw ping raw|dgram HOST N | sniff IFNAME N")
	}
	if err != nil {
		fmt.Fprintln(os.Stderr, "go:", err)
		os.Exit(1)
	}
}
