// SPDX-License-Identifier: BSD-3-Clause

// gocopy - io.Copy picks sendfile/splice by itself.
//
//	gocopy send HOST PORT FILE        io.Copy(conn, file)  -> sendfile(2)
//	gocopy proxy LPORT HOST PORT      io.Copy(conn, conn)  -> splice(2) via a pipe
//
// io.Copy checks whether the destination implements io.ReaderFrom:
// *net.TCPConn does, and its ReadFrom recognizes an *os.File source
// (sendfile) and a TCP or Unix stream source (splice). Nothing in the code
// asks for zero-copy: strace shows it (X.9).
package main

import (
	"fmt"
	"io"
	"net"
	"os"
	"time"
)

func send(addr, file string) error {
	f, err := os.Open(file)
	if err != nil {
		return err
	}
	defer f.Close()
	c, err := net.Dial("tcp", addr)
	if err != nil {
		return err
	}
	defer c.Close()
	t0 := time.Now()
	n, err := io.Copy(c, f)
	if err != nil {
		return err
	}
	c.(*net.TCPConn).CloseWrite()
	io.Copy(io.Discard, c) // wait for the sink's close
	fmt.Printf("go send: %d bytes in %.1f ms (io.Copy file -> TCP)\n", n,
		float64(time.Since(t0).Microseconds())/1e3)
	return nil
}

func proxy(lport, target string) error {
	ln, err := net.Listen("tcp", ":"+lport)
	if err != nil {
		return err
	}
	fmt.Println("go proxy: :" + lport + " -> " + target)
	in, err := ln.Accept() // one connection is enough for the demo
	if err != nil {
		return err
	}
	out, err := net.Dial("tcp", target)
	if err != nil {
		return err
	}
	n, err := io.Copy(out, in) // TCP -> TCP: splice through a pipe
	out.(*net.TCPConn).CloseWrite()
	io.Copy(in, out) // returns when the sink closes
	in.Close()
	out.Close()
	fmt.Printf("go proxy: forwarded %d bytes\n", n)
	return err
}

func main() {
	a := os.Args[1:]
	var err error
	switch {
	case len(a) == 4 && a[0] == "send":
		err = send(net.JoinHostPort(a[1], a[2]), a[3])
	case len(a) == 4 && a[0] == "proxy":
		err = proxy(a[1], net.JoinHostPort(a[2], a[3]))
	default:
		err = fmt.Errorf(
			"usage: gocopy send HOST PORT FILE | proxy LPORT HOST PORT")
	}
	if err != nil {
		fmt.Fprintln(os.Stderr, "go:", err)
		os.Exit(1)
	}
}
