// SPDX-License-Identifier: BSD-3-Clause

// echo_server - concurrent TCP echo server in Go: one goroutine per connection.
//
//	echo_server PORT
//
// Each goroutine "blocks" in Read(), but the runtime has made the socket
// non-blocking: Read() gets EAGAIN, registers the fd in the netpoller (one
// epoll instance per process, edge-triggered) and parks the goroutine. The
// scheduler calls netpoll() (epoll_pwait) when it runs out of work and makes
// the goroutines whose sockets became ready runnable again. GOMAXPROCS
// threads run goroutines; blocking system calls get extra threads.
package main

import (
	"fmt"
	"net"
	"os"
	"os/signal"
	"runtime"
	"sync/atomic"
	"syscall"
)

var conns atomic.Int64

func handle(c net.Conn) {
	defer c.Close()
	buf := make([]byte, 65536)
	for {
		n, err := c.Read(buf)
		if err != nil { // io.EOF or a reset
			return
		}
		if _, err := c.Write(buf[:n]); err != nil { // Write loops on short writes
			return
		}
	}
}

func main() {
	if len(os.Args) != 2 {
		fmt.Fprintln(os.Stderr, "usage: echo_server PORT")
		os.Exit(2)
	}
	ln, err := net.Listen("tcp", ":"+os.Args[1])
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	fmt.Printf("go server on %v, GOMAXPROCS=%d\n", ln.Addr(), runtime.GOMAXPROCS(0))
	sig := make(chan os.Signal, 1)
	signal.Notify(sig, syscall.SIGINT, syscall.SIGTERM)
	go func() {
		<-sig
		fmt.Printf("go server: %d connections served\n", conns.Load())
		os.Exit(0)
	}()
	for {
		c, err := ln.Accept()
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			continue
		}
		conns.Add(1)
		go handle(c)
	}
}
