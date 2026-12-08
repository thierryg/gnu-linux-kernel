// SPDX-License-Identifier: BSD-3-Clause
//! unixsock - AF_UNIX in Rust: same commands as unixsock.c.
//!
//!   unixsock server PATH FILE | client PATH | dgram PATH
//!
//! std has UnixListener/UnixStream/UnixDatagram and abstract names
//! (SocketAddrExt::from_abstract_name, Rust 1.70). Peer credentials and
//! SCM_RIGHTS are still unstable in std (unix_socket_ancillary_data,
//! peer_credentials_unix_socket), so they go through netsys (FFI): the
//! cmsg buffer is laid out by hand, exactly like CMSG_SPACE() in C.
use netsys::*;
use std::fs::File;
use std::io::{self, Read};
use std::os::fd::{AsRawFd, FromRawFd};
use std::os::linux::net::SocketAddrExt;
use std::os::unix::net::{SocketAddr, UnixDatagram, UnixListener, UnixStream};
use std::{env, mem, process};

/// "@name" = abstract name; a path name is unlinked first when binding
fn addr(path: &str, binding: bool) -> io::Result<SocketAddr> {
    match path.strip_prefix('@') {
        Some(name) => SocketAddr::from_abstract_name(name.as_bytes()),
        None => {
            if binding {
                let _ = std::fs::remove_file(path); // stale file: EADDRINUSE
            }
            SocketAddr::from_pathname(path)
        }
    }
}

// CMSG_SPACE(sizeof(int)) = 16 + 8 on x86_64: header, int, padding to 8
const CMSG_HDR: usize = mem::size_of::<CmsgHdr>();
const CMSG_SPACE_INT: usize = CMSG_HDR + 8;

fn send_fd(s: &UnixStream, fd: i32) -> io::Result<()> {
    let mut byte = [b'F'];
    let mut iov = IoVec { base: byte.as_mut_ptr().cast(), len: 1 };
    let mut ctl = [0u64; CMSG_SPACE_INT / 8]; // u64 array: 8-byte aligned
    let hdr = CmsgHdr { len: CMSG_HDR + 4, level: SOL_SOCKET, ty: SCM_RIGHTS };
    unsafe {
        let p = ctl.as_mut_ptr() as *mut u8;
        std::ptr::write_unaligned(p as *mut CmsgHdr, hdr);
        std::ptr::write_unaligned(p.add(CMSG_HDR) as *mut i32, fd);
    }
    let m = MsgHdr { name: std::ptr::null_mut(), namelen: 0, iov: &mut iov, iovlen: 1,
                     control: ctl.as_mut_ptr().cast(), controllen: CMSG_SPACE_INT,
                     flags: 0 };
    cvt(unsafe { sendmsg(s.as_raw_fd(), &m, 0) }).map(|_| ())
}

fn recv_fd(s: &UnixStream) -> io::Result<i32> {
    const MSG_CMSG_CLOEXEC: i32 = 0x40000000;
    let mut byte = [0u8];
    let mut iov = IoVec { base: byte.as_mut_ptr().cast(), len: 1 };
    let mut ctl = [0u64; CMSG_SPACE_INT / 8];
    let mut m = MsgHdr { name: std::ptr::null_mut(), namelen: 0, iov: &mut iov,
                         iovlen: 1, control: ctl.as_mut_ptr().cast(),
                         controllen: CMSG_SPACE_INT, flags: 0 };
    cvt(unsafe { recvmsg(s.as_raw_fd(), &mut m, MSG_CMSG_CLOEXEC) })?;
    let p = ctl.as_ptr() as *const u8;
    let hdr: CmsgHdr = unsafe { std::ptr::read_unaligned(p as *const CmsgHdr) };
    if m.controllen < CMSG_HDR + 4 || hdr.level != SOL_SOCKET || hdr.ty != SCM_RIGHTS {
        return Err(io::Error::other("no SCM_RIGHTS received"));
    }
    Ok(unsafe { std::ptr::read_unaligned(p.add(CMSG_HDR) as *const i32) })
}

fn run(a: &[&str]) -> io::Result<()> {
    match a {
        ["server", path, file] => {
            let ln = UnixListener::bind_addr(&addr(path, true)?)?;
            println!("rust server: listening on {path}");
            let (c, _) = ln.accept()?;
            let (cred, _) = get_struct::<Ucred>(c.as_raw_fd(), SOL_SOCKET, SO_PEERCRED)?;
            println!("rust server: peer pid={} uid={} gid={}", cred.pid, cred.uid,
                     cred.gid);
            let f = File::open(file)?;
            send_fd(&c, f.as_raw_fd())?;
            println!("rust server: sent fd {} ({file})", f.as_raw_fd());
            if !path.starts_with('@') {
                std::fs::remove_file(path)?;
            }
            Ok(())
        }
        ["client", path] => {
            let s = UnixStream::connect_addr(&addr(path, false)?)?;
            let fd = recv_fd(&s)?;
            let mut f = unsafe { File::from_raw_fd(fd) }; // we own it now
            let mut data = String::new();
            f.read_to_string(&mut data)?;
            println!("rust client: uid {} got fd {fd}, read: {}", unsafe { getuid() },
                     data.trim_end());
            Ok(())
        }
        ["dgram", path] => {
            let r = UnixDatagram::bind_addr(&addr(path, true)?)?;
            let s = UnixDatagram::unbound()?;
            s.connect_addr(&addr(path, false)?)?;
            for m in ["one", "a longer second message", "3"] {
                s.send(m.as_bytes())?;
            }
            let mut buf = [0u8; 256];
            for i in 0..3 {
                let n = r.recv(&mut buf)?;
                println!("rust dgram: message {i}: {n} bytes {:?}",
                         String::from_utf8_lossy(&buf[..n]));
            }
            if !path.starts_with('@') {
                std::fs::remove_file(path)?;
            }
            Ok(())
        }
        _ => Err(io::Error::other("usage: unixsock server PATH FILE | client PATH | \
                                   dgram PATH")),
    }
}

fn main() {
    let args: Vec<String> = env::args().skip(1).collect();
    let a: Vec<&str> = args.iter().map(String::as_str).collect();
    if let Err(e) = run(&a) {
        eprintln!("rust: {e}");
        process::exit(1);
    }
}
