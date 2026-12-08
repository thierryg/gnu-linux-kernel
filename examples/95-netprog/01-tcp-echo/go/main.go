// SPDX-License-Identifier: BSD-3-Clause

// tcp_echo - blocking-style TCP echo server and client in Go (standard library).
//
//	tcp_echo server PORT [MAXCONN] | client HOST PORT MESSAGE
//
// net.Listen("tcp", "[::]:PORT") creates a dual-stack socket: the runtime sets
// IPV6_V6ONLY=0 itself. The code looks blocking, but every socket is
// non-blocking underneath and parked goroutines wait in the runtime netpoller
// (epoll), see X.3. SIGINT/SIGTERM close the listener, which makes Accept()
// return net.ErrClosed: that is Go's graceful-shutdown idiom.
package main

import (
	"errors"
	"fmt"
	"io"
	"net"
	"os"
	"os/signal"
	"strconv"
	"sync/atomic"
	"syscall"
)

func server(port string, maxconn int) error {
	ln, err := net.Listen("tcp", net.JoinHostPort("::", port))
	if err != nil {
		return err
	}
	fmt.Println("go server: listening on", ln.Addr())
	sig := make(chan os.Signal, 1)
	signal.Notify(sig, syscall.SIGINT, syscall.SIGTERM)
	var stopped atomic.Bool
	go func() {
		<-sig
		stopped.Store(true)
		ln.Close() // unblocks Accept()
	}()
	served := 0
	for maxconn == 0 || served < maxconn {
		c, err := ln.Accept()
		if errors.Is(err, net.ErrClosed) {
			break
		} else if err != nil {
			return err
		}
		fmt.Println("go server: connection from", c.RemoteAddr())
		// io.Copy loops until EOF; *net.TCPConn implements ReaderFrom, see X.9
		if _, err := io.Copy(c, c); err != nil {
			fmt.Fprintln(os.Stderr, "copy:", err)
		}
		c.Close()
		served++
	}
	what := "done"
	if stopped.Load() {
		what = "signal received, exiting"
	}
	fmt.Printf("go server: %s after %d connection(s)\n", what, served)
	return nil
}

func client(host, port, msg string) error {
	c, err := net.Dial("tcp", net.JoinHostPort(host, port))
	if err != nil {
		return err
	}
	defer c.Close()
	fmt.Printf("go client: %v -> %v\n", c.LocalAddr(), c.RemoteAddr())
	if _, err := io.WriteString(c, msg); err != nil {
		return err
	}
	c.(*net.TCPConn).CloseWrite() // shutdown(SHUT_WR)
	echo, err := io.ReadAll(c)
	if err != nil {
		return err
	}
	fmt.Printf("go client: echo %q (%d bytes)\n", echo, len(echo))
	return nil
}

func main() {
	var err error
	switch {
	case len(os.Args) >= 3 && os.Args[1] == "server":
		maxconn := 0
		if len(os.Args) > 3 {
			maxconn, _ = strconv.Atoi(os.Args[3])
		}
		err = server(os.Args[2], maxconn)
	case len(os.Args) == 5 && os.Args[1] == "client":
		err = client(os.Args[2], os.Args[3], os.Args[4])
	default:
		fmt.Fprintln(os.Stderr,
			"usage: tcp_echo server PORT [MAXCONN] | client HOST PORT MSG")
		os.Exit(2)
	}
	if err != nil {
		fmt.Fprintln(os.Stderr, "error:", err)
		os.Exit(1)
	}
}
