// SPDX-License-Identifier: BSD-3-Clause

// udp - UDP in Go (standard library): same commands as udp.c.
//
//	udp server PORT N | client HOST PORT MSG | mrecv GROUP PORT IFADDR N
//	udp msend GROUP PORT IFADDR MSG | bsend BCAST PORT MSG
//
// Two Go specifics: the runtime sets SO_BROADCAST on every IPv4 UDP socket
// (so bsend needs nothing), and options the net package does not wrap are
// set from a Control hook that receives the raw descriptor before bind().
package main

import (
	"fmt"
	"net"
	"os"
	"strconv"
	"syscall"
	"time"
)

func receive(c *net.UDPConn, n int, echo bool) error {
	buf := make([]byte, 2048)
	for i := 0; i < n; i++ {
		c.SetReadDeadline(time.Now().Add(5 * time.Second))
		r, peer, err := c.ReadFromUDP(buf)
		if err != nil {
			return err
		}
		fmt.Printf("go: %d bytes from %v: %s\n", r, peer, buf[:r])
		if echo {
			c.WriteToUDP(buf[:r], peer)
		}
	}
	return nil
}

// interface owning the IPv4 address ip
func ifaceOf(ip net.IP) (*net.Interface, error) {
	ifs, err := net.Interfaces()
	if err != nil {
		return nil, err
	}
	for i := range ifs {
		addrs, _ := ifs[i].Addrs()
		for _, a := range addrs {
			if n, ok := a.(*net.IPNet); ok && n.IP.Equal(ip) {
				return &ifs[i], nil
			}
		}
	}
	return nil, fmt.Errorf("no interface has %v", ip)
}

func run(a []string) error {
	port := func(s string) int { p, _ := strconv.Atoi(s); return p }
	switch {
	case len(a) == 3 && a[0] == "server":
		c, err := net.ListenUDP("udp4", &net.UDPAddr{Port: port(a[1])})
		if err != nil {
			return err
		}
		fmt.Println("go: udp server on", c.LocalAddr())
		n, _ := strconv.Atoi(a[2])
		return receive(c, n, true)
	case len(a) == 4 && a[0] == "client":
		// DialUDP = socket() + connect(): ICMP errors become ECONNREFUSED
		c, err := net.DialUDP("udp4", nil,
			&net.UDPAddr{IP: net.ParseIP(a[1]), Port: port(a[2])})
		if err != nil {
			return err
		}
		c.Write([]byte(a[3]))
		c.SetReadDeadline(time.Now().Add(time.Second))
		buf := make([]byte, 2048)
		r, err := c.Read(buf)
		if err != nil {
			fmt.Println("go client:", err)
			return nil
		}
		fmt.Printf("go client: reply %q from %v\n", buf[:r], c.RemoteAddr())
	case len(a) == 5 && a[0] == "mrecv":
		ifi, err := ifaceOf(net.ParseIP(a[3]))
		if err != nil {
			return err
		}
		// ListenMulticastUDP: SO_REUSEADDR, bind(0.0.0.0:port), IP_ADD_MEMBERSHIP
		c, err := net.ListenMulticastUDP("udp4", ifi,
			&net.UDPAddr{IP: net.ParseIP(a[1]), Port: port(a[2])})
		if err != nil {
			return err
		}
		fmt.Printf("go: joined %s on %s (%s), port %s\n",
			a[1], ifi.Name, a[3], a[2])
		n, _ := strconv.Atoi(a[4])
		return receive(c, n, false)
	case len(a) == 5 && a[0] == "msend":
		ifa := net.ParseIP(a[3]).To4()
		d := net.Dialer{Control: func(_, _ string, rc syscall.RawConn) error {
			var serr error
			err := rc.Control(func(fd uintptr) {
				s, ip := int(fd), syscall.IPPROTO_IP
				serr = syscall.SetsockoptInet4Addr(s, ip,
					syscall.IP_MULTICAST_IF, [4]byte(ifa))
				if serr == nil {
					serr = syscall.SetsockoptInt(s, ip,
						syscall.IP_MULTICAST_LOOP, 0)
				}
			})
			if err != nil {
				return err
			}
			return serr
		}}
		c, err := d.Dial("udp4", net.JoinHostPort(a[1], a[2]))
		if err != nil {
			return err
		}
		if _, err := c.Write([]byte(a[4])); err != nil {
			return err
		}
		fmt.Printf("go: sent %q to %s:%s via %s\n", a[4], a[1], a[2], a[3])
	case len(a) == 4 && a[0] == "bsend":
		c, err := net.DialUDP("udp4", nil,
			&net.UDPAddr{IP: net.ParseIP(a[1]), Port: port(a[2])})
		if err != nil {
			return err
		}
		if _, err := c.Write([]byte(a[3])); err != nil {
			return err
		}
		fmt.Printf("go: broadcast %q to %s:%s (SO_BROADCAST: runtime)\n",
			a[3], a[1], a[2])
	default:
		return fmt.Errorf("usage: see the comment at the top of main.go")
	}
	return nil
}

func main() {
	if err := run(os.Args[1:]); err != nil {
		fmt.Fprintln(os.Stderr, "go:", err)
		os.Exit(1)
	}
}
