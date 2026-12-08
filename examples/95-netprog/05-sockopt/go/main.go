// SPDX-License-Identifier: BSD-3-Clause

// tcpinfo - socket options and TCP_INFO from Go (standard library).
//
//	tcpinfo HOST PORT BYTES [CC]
//
// The net package wraps TCP_NODELAY (on by default in Go!), SO_KEEPALIVE
// and the keepalive timers (net.KeepAliveConfig, Go 1.23), SO_SNDBUF.
// TCP_CONGESTION and TCP_INFO need the raw descriptor: syscall.RawConn.
// The frozen syscall package has the struct (syscall.TCPInfo, 104 bytes, up
// to tcpi_total_retrans) but no getter (golang.org/x/sys/unix has both):
// a raw getsockopt fills a 232-byte buffer, read through syscall.TCPInfo
// for the old fields and with encoding/binary for the newer ones.
package main

import (
	"encoding/binary"
	"fmt"
	"net"
	"os"
	"strconv"
	"syscall"
	"time"
	"unsafe"
)

func main() {
	if len(os.Args) < 4 {
		fmt.Fprintln(os.Stderr, "usage: tcpinfo HOST PORT BYTES [CC]")
		os.Exit(2)
	}
	total, _ := strconv.Atoi(os.Args[3])
	d := net.Dialer{
		KeepAliveConfig: net.KeepAliveConfig{Enable: true, Idle: 60 * time.Second,
			Interval: 10 * time.Second, Count: 5},
		Control: func(_, _ string, rc syscall.RawConn) error { // before connect()
			var err error
			rc.Control(func(fd uintptr) {
				s, tcp := int(fd), syscall.IPPROTO_TCP
				err = syscall.SetsockoptInt(s, syscall.SOL_SOCKET,
					syscall.SO_SNDBUF, 65536)
				if err == nil && len(os.Args) > 4 {
					err = syscall.SetsockoptString(s, tcp,
						syscall.TCP_CONGESTION, os.Args[4])
				}
			})
			return err
		},
	}
	c, err := d.Dial("tcp4", net.JoinHostPort(os.Args[1], os.Args[2]))
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	rc, _ := c.(*net.TCPConn).SyscallConn()
	geti := func(level, name int) (v int) {
		rc.Control(func(fd uintptr) {
			v, _ = syscall.GetsockoptInt(int(fd), level, name)
		})
		return
	}
	var cc string
	rc.Control(func(fd uintptr) {
		b := make([]byte, 16)
		l := uint32(len(b))
		syscall.Syscall6(syscall.SYS_GETSOCKOPT, fd, syscall.IPPROTO_TCP,
			syscall.TCP_CONGESTION, uintptr(unsafe.Pointer(&b[0])),
			uintptr(unsafe.Pointer(&l)), 0)
		cc = string(b[:clen(b)])
	})
	fmt.Printf("go: nodelay=%d keepalive=%d idle=%d intvl=%d cnt=%d\n",
		geti(syscall.IPPROTO_TCP, syscall.TCP_NODELAY),
		geti(syscall.SOL_SOCKET, syscall.SO_KEEPALIVE),
		geti(syscall.IPPROTO_TCP, syscall.TCP_KEEPIDLE),
		geti(syscall.IPPROTO_TCP, syscall.TCP_KEEPINTVL),
		geti(syscall.IPPROTO_TCP, syscall.TCP_KEEPCNT))
	fmt.Printf("go: SO_SNDBUF set 65536, got %d (doubled); SO_RCVBUF %d; "+
		"congestion %s\n",
		geti(syscall.SOL_SOCKET, syscall.SO_SNDBUF),
		geti(syscall.SOL_SOCKET, syscall.SO_RCVBUF), cc)

	buf := make([]byte, 65536)
	t0 := time.Now()
	for left := total; left > 0; {
		n := min(left, len(buf))
		if _, err := c.Write(buf[:n]); err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		left -= n
	}
	el := time.Since(t0)

	raw := make([]byte, 232)
	l := uint32(len(raw))
	rc.Control(func(fd uintptr) {
		syscall.Syscall6(syscall.SYS_GETSOCKOPT, fd, syscall.IPPROTO_TCP,
			syscall.TCP_INFO, uintptr(unsafe.Pointer(&raw[0])),
			uintptr(unsafe.Pointer(&l)), 0)
	})
	ti := (*syscall.TCPInfo)(unsafe.Pointer(&raw[0]))
	le := binary.LittleEndian
	fmt.Printf("go: sent %d bytes in %d ms; TCP_INFO (%d bytes, "+
		"syscall.TCPInfo = %d):\n",
		total, el.Milliseconds(), l, unsafe.Sizeof(*ti))
	fmt.Printf("go:   rtt=%d us rttvar=%d us min_rtt=%d us snd_mss=%d pmtu=%d\n",
		ti.Rtt, ti.Rttvar, le.Uint32(raw[148:]), ti.Snd_mss, ti.Pmtu)
	fmt.Printf("go:   snd_cwnd=%d ssthresh=%d total_retrans=%d lost=%d unacked=%d\n",
		ti.Snd_cwnd, ti.Snd_ssthresh, ti.Total_retrans, ti.Lost, ti.Unacked)
	fmt.Printf("go:   delivery_rate=%.1f Mbit/s bytes_acked=%d (offsets 160, 120)\n",
		float64(le.Uint64(raw[160:]))*8/1e6, le.Uint64(raw[120:]))
	c.Close()
}

func clen(b []byte) int {
	for i, x := range b {
		if x == 0 {
			return i
		}
	}
	return len(b)
}
