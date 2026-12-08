// SPDX-License-Identifier: BSD-3-Clause

// unixsock - AF_UNIX in Go: same commands as unixsock.c.
//
//	unixsock server PATH FILE | client PATH | dgram PATH
//
// The net package understands abstract names ("@name"). Credentials and
// descriptor passing use the syscall package: GetsockoptUcred on the raw
// descriptor, UnixRights/ParseUnixRights to build and parse SCM_RIGHTS.
package main

import (
	"fmt"
	"net"
	"os"
	"syscall"
)

func server(path, file string) error {
	if path[0] != '@' {
		os.Remove(path)
	}
	ln, err := net.ListenUnix("unix", &net.UnixAddr{Name: path, Net: "unix"})
	if err != nil {
		return err
	}
	defer ln.Close() // also unlinks a path name it created
	fmt.Println("go server: listening on", path)
	c, err := ln.AcceptUnix()
	if err != nil {
		return err
	}
	defer c.Close()
	rc, err := c.SyscallConn() // access to the raw fd without leaving the netpoller
	if err != nil {
		return err
	}
	var cred *syscall.Ucred
	var cerr error
	rc.Control(func(fd uintptr) {
		cred, cerr = syscall.GetsockoptUcred(int(fd), syscall.SOL_SOCKET,
			syscall.SO_PEERCRED)
	})
	if cerr != nil {
		return cerr
	}
	fmt.Printf("go server: peer pid=%d uid=%d gid=%d\n", cred.Pid, cred.Uid, cred.Gid)
	f, err := os.Open(file)
	if err != nil {
		return err
	}
	defer f.Close()
	oob := syscall.UnixRights(int(f.Fd()))
	if _, _, err := c.WriteMsgUnix([]byte{'F'}, oob, nil); err != nil {
		return err
	}
	fmt.Printf("go server: sent fd %d (%s)\n", f.Fd(), file)
	return nil
}

func client(path string) error {
	c, err := net.DialUnix("unix", nil, &net.UnixAddr{Name: path, Net: "unix"})
	if err != nil {
		return err
	}
	defer c.Close()
	buf := make([]byte, 1)
	oob := make([]byte, syscall.CmsgSpace(4))
	_, oobn, _, _, err := c.ReadMsgUnix(buf, oob) // recvmsg(MSG_CMSG_CLOEXEC)
	if err != nil {
		return err
	}
	msgs, err := syscall.ParseSocketControlMessage(oob[:oobn])
	if err != nil || len(msgs) == 0 {
		return fmt.Errorf("no control message: %v", err)
	}
	fds, err := syscall.ParseUnixRights(&msgs[0])
	if err != nil {
		return err
	}
	f := os.NewFile(uintptr(fds[0]), "received")
	defer f.Close()
	data := make([]byte, 256)
	n, _ := f.Read(data)
	fmt.Printf("go client: uid %d got fd %d, read: %s", os.Getuid(), fds[0], data[:n])
	return nil
}

func dgram(path string) error {
	if path[0] != '@' {
		os.Remove(path)
	}
	addr := &net.UnixAddr{Name: path, Net: "unixgram"}
	r, err := net.ListenUnixgram("unixgram", addr)
	if err != nil {
		return err
	}
	defer r.Close()
	s, err := net.DialUnix("unixgram", nil, addr)
	if err != nil {
		return err
	}
	defer s.Close()
	for _, m := range []string{"one", "a longer second message", "3"} {
		s.Write([]byte(m))
	}
	buf := make([]byte, 256)
	for i := 0; i < 3; i++ {
		n, _ := r.Read(buf)
		fmt.Printf("go dgram: message %d: %d bytes %q\n", i, n, buf[:n])
	}
	return nil
}

func main() {
	var err error
	a := os.Args[1:]
	switch {
	case len(a) == 3 && a[0] == "server":
		err = server(a[1], a[2])
	case len(a) == 2 && a[0] == "client":
		err = client(a[1])
	case len(a) == 2 && a[0] == "dgram":
		err = dgram(a[1])
	default:
		err = fmt.Errorf(
			"usage: unixsock server PATH FILE | client PATH | dgram PATH")
	}
	if err != nil {
		fmt.Fprintln(os.Stderr, "go:", err)
		os.Exit(1)
	}
}
