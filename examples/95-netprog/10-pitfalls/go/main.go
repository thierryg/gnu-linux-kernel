// SPDX-License-Identifier: BSD-3-Clause

// sigpipe - write twice to a TCP peer that has closed, from Go.
//
//	sigpipe HOST PORT
//
// The Go runtime installs a SIGPIPE handler: a broken pipe on descriptors 1
// and 2 kills the program as in C, on any other descriptor (sockets) the
// signal is ignored and Write returns syscall.EPIPE.
package main

import (
	"errors"
	"fmt"
	"net"
	"os"
	"syscall"
	"time"
)

func main() {
	if len(os.Args) != 3 {
		fmt.Fprintln(os.Stderr, "usage: sigpipe HOST PORT")
		os.Exit(2)
	}
	c, err := net.Dial("tcp", net.JoinHostPort(os.Args[1], os.Args[2]))
	if err != nil {
		fmt.Fprintln(os.Stderr, err)
		os.Exit(1)
	}
	time.Sleep(100 * time.Millisecond)
	for i := 1; i <= 2; i++ {
		n, err := c.Write([]byte("x"))
		fmt.Printf("go: write %d: n=%d err=%v (EPIPE: %v)\n", i, n, err,
			errors.Is(err, syscall.EPIPE))
		time.Sleep(100 * time.Millisecond)
	}
}
