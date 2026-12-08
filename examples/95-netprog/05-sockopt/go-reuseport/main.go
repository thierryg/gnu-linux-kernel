// SPDX-License-Identifier: BSD-3-Clause

// reuseport - SO_REUSEPORT in Go: N listeners on one port in one process.
//
//	reuseport PORT NLISTENERS NCONN
//
// net.ListenConfig.Control runs between socket() and bind(): the place to
// set SO_REUSEPORT. Each listener has its own accept queue and goroutine;
// the kernel picks the listener from a hash of the connection's 4-tuple.
package main

import (
	"context"
	"fmt"
	"net"
	"os"
	"strconv"
	"sync"
	"syscall"
)

func main() {
	if len(os.Args) != 4 {
		fmt.Fprintln(os.Stderr, "usage: reuseport PORT NLISTENERS NCONN")
		os.Exit(2)
	}
	addr := "127.0.0.1:" + os.Args[1]
	nl, _ := strconv.Atoi(os.Args[2])
	nconn, _ := strconv.Atoi(os.Args[3])
	lc := net.ListenConfig{Control: func(_, _ string, rc syscall.RawConn) error {
		var err error
		rc.Control(func(fd uintptr) {
			// SO_REUSEPORT = 15: the frozen syscall package has no name for
			// it on Linux (golang.org/x/sys/unix.SO_REUSEPORT does)
			err = syscall.SetsockoptInt(int(fd), syscall.SOL_SOCKET, 15, 1)
		})
		return err
	}}
	counts := make([]int, nl)
	var wg sync.WaitGroup
	lns := make([]net.Listener, nl)
	for i := range lns {
		ln, err := lc.Listen(context.Background(), "tcp4", addr)
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		lns[i] = ln
		wg.Add(1)
		go func(i int) {
			defer wg.Done()
			for {
				c, err := lns[i].Accept()
				if err != nil {
					return // listener closed
				}
				counts[i]++
				c.Close()
			}
		}(i)
	}
	for i := 0; i < nconn; i++ {
		c, err := net.Dial("tcp4", addr)
		if err != nil {
			fmt.Fprintln(os.Stderr, err)
			os.Exit(1)
		}
		buf := make([]byte, 1)
		c.Read(buf) // wait for the server's close: the accept has happened
		c.Close()
	}
	for _, ln := range lns {
		ln.Close()
	}
	wg.Wait()
	for i, n := range counts {
		fmt.Printf("go listener %d: %d connections\n", i, n)
	}
}
