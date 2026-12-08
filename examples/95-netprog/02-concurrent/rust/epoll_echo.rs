// SPDX-License-Identifier: BSD-3-Clause
//! epoll_echo - event-driven TCP echo server in Rust: std sockets in
//! non-blocking mode + raw epoll(7) through FFI (what the mio crate does, and
//! therefore what tokio does underneath).
//!
//!   epoll_echo PORT
//!
//! Level-triggered; each connection is identified by a token stored in
//! epoll_event.data (mio's Token). Pending output is kept per connection and
//! flushed on EPOLLOUT.
use netsys::*;
use std::collections::HashMap;
use std::io::{self, ErrorKind, Read, Write};
use std::net::{TcpListener, TcpStream};
use std::os::fd::{AsRawFd, FromRawFd, OwnedFd};
use std::{env, process};

struct Conn {
    s: TcpStream,
    out: Vec<u8>, // bytes not yet accepted by the kernel
}

struct Poller(OwnedFd); // the epoll fd, closed on drop

impl Poller {
    fn new() -> io::Result<Self> {
        let fd = cvt(unsafe { epoll_create1(EPOLL_CLOEXEC) })?;
        Ok(Poller(unsafe { OwnedFd::from_raw_fd(fd) }))
    }
    fn ctl(&self, op: i32, fd: i32, events: u32, token: u64) -> io::Result<()> {
        let mut ev = EpollEvent { events, data: token };
        cvt(unsafe { epoll_ctl(self.0.as_raw_fd(), op, fd, &mut ev) }).map(|_| ())
    }
    fn wait(&self, evs: &mut [EpollEvent]) -> io::Result<usize> {
        let n = unsafe {
            epoll_wait(self.0.as_raw_fd(), evs.as_mut_ptr(), evs.len() as i32, -1)
        };
        cvt(n).map(|n| n as usize)
    }
}

/// Read what is available and echo it; Ok(false) means "close this one".
fn on_event(p: &Poller, tok: u64, c: &mut Conn, buf: &mut [u8]) -> io::Result<bool> {
    if c.out.is_empty() {
        match c.s.read(buf) {
            Ok(0) => return Ok(false),
            Ok(n) => c.out.extend_from_slice(&buf[..n]),
            Err(e) if e.kind() == ErrorKind::WouldBlock => return Ok(true),
            Err(e) => return Err(e),
        }
    }
    while !c.out.is_empty() {
        match c.s.write(&c.out) {
            Ok(n) => {
                c.out.drain(..n);
            }
            Err(e) if e.kind() == ErrorKind::WouldBlock => break,
            Err(e) => return Err(e),
        }
    }
    // interest: writable while output is pending, readable otherwise
    let ev = if c.out.is_empty() { EPOLLIN } else { EPOLLOUT };
    p.ctl(EPOLL_CTL_MOD, c.s.as_raw_fd(), ev, tok)?;
    Ok(true)
}

fn run(port: &str) -> io::Result<()> {
    let ln = TcpListener::bind(format!("[::]:{port}"))?;
    ln.set_nonblocking(true)?;
    let p = Poller::new()?;
    p.ctl(EPOLL_CTL_ADD, ln.as_raw_fd(), EPOLLIN, 0)?; // token 0 = listener
    println!("rust epoll server on {}", ln.local_addr()?);
    let mut conns: HashMap<u64, Conn> = HashMap::new();
    let mut next: u64 = 1;
    let mut evs = [EpollEvent::default(); 64];
    let mut buf = vec![0u8; 65536];
    loop {
        let n = match p.wait(&mut evs) {
            Err(e) if e.kind() == ErrorKind::Interrupted => continue,
            r => r?,
        };
        for ev in &evs[..n] {
            let tok = ev.data; // copy out of the packed struct
            if tok == 0 {
                loop {
                    match ln.accept() {
                        Ok((s, _)) => {
                            s.set_nonblocking(true)?;
                            p.ctl(EPOLL_CTL_ADD, s.as_raw_fd(), EPOLLIN, next)?;
                            conns.insert(next, Conn { s, out: Vec::new() });
                            next += 1;
                        }
                        Err(e) if e.kind() == ErrorKind::WouldBlock => break,
                        Err(e) => return Err(e),
                    }
                }
                continue;
            }
            let keep = match conns.get_mut(&tok) {
                Some(c) => on_event(&p, tok, c, &mut buf).unwrap_or(false),
                None => continue,
            };
            if !keep {
                conns.remove(&tok); // drop closes the fd, epoll forgets it
            }
        }
    }
}

fn main() {
    let port = env::args().nth(1).unwrap_or_else(|| {
        eprintln!("usage: epoll_echo PORT");
        process::exit(2)
    });
    if let Err(e) = run(&port) {
        eprintln!("error: {e}");
        process::exit(1);
    }
}
