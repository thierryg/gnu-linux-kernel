// SPDX-License-Identifier: BSD-3-Clause
//! tcpinfo - socket options and TCP_INFO from Rust (std + netsys FFI).
//!
//!   tcpinfo HOST PORT BYTES [CC]
//!
//! std::net::TcpStream has set_nodelay() but nothing for keepalive timers,
//! buffer sizes, congestion control or TCP_INFO, and TcpStream::connect()
//! gives no hook between socket() and connect() (SO_SNDBUF and
//! TCP_CONGESTION belong there). So socket() and connect() are FFI calls and
//! the descriptor is wrapped in a TcpStream (FromRawFd) for the I/O; this is
//! what the socket2 crate packages.
use netsys::*;
use std::ffi::c_void;
use std::io::{self, Write};
use std::net::{Ipv4Addr, TcpStream};
use std::os::fd::{AsRawFd, FromRawFd};
use std::time::Instant;
use std::{env, process};

extern "C" {
    fn connect(fd: i32, addr: *const c_void, len: SockLen) -> i32;
}

#[repr(C)]
struct SockaddrIn {
    family: u16,
    port: u16, // network byte order
    addr: [u8; 4],
    zero: [u8; 8],
}

fn run(host: &str, port: u16, total: usize, cc: Option<&str>) -> io::Result<()> {
    let fd = cvt(unsafe { socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0) })?;
    // take ownership at once: the descriptor is closed on every error path
    let mut s = unsafe { TcpStream::from_raw_fd(fd) };
    set_int(fd, SOL_SOCKET, SO_KEEPALIVE, 1)?;
    set_int(fd, IPPROTO_TCP, TCP_KEEPIDLE, 60)?;
    set_int(fd, IPPROTO_TCP, TCP_KEEPINTVL, 10)?;
    set_int(fd, IPPROTO_TCP, TCP_KEEPCNT, 5)?;
    set_int(fd, SOL_SOCKET, SO_SNDBUF, 65536)?;
    if let Some(cc) = cc {
        cvt(unsafe { setsockopt(fd, IPPROTO_TCP, TCP_CONGESTION, cc.as_ptr().cast(),
                                cc.len() as SockLen) })?;
    }
    let ip: Ipv4Addr = host.parse().map_err(|_| io::Error::other("bad address"))?;
    let sa = SockaddrIn { family: AF_INET as u16, port: port.to_be(), addr: ip.octets(),
                          zero: [0; 8] };
    cvt(unsafe { connect(fd, (&sa as *const SockaddrIn).cast(), 16) })?;
    s.set_nodelay(true)?; // the one option std wraps
    let (name, _) = get_struct::<[u8; 16]>(fd, IPPROTO_TCP, TCP_CONGESTION)?;
    let cc = String::from_utf8_lossy(&name).trim_end_matches('\0').to_string();
    let tcp = |name| get_int(fd, IPPROTO_TCP, name);
    println!("rust: nodelay={} keepalive={} idle={} intvl={} cnt={}",
             tcp(TCP_NODELAY)?, get_int(fd, SOL_SOCKET, SO_KEEPALIVE)?,
             tcp(TCP_KEEPIDLE)?, tcp(TCP_KEEPINTVL)?, tcp(TCP_KEEPCNT)?);
    println!("rust: SO_SNDBUF set 65536, got {} (doubled); SO_RCVBUF {}; congestion {cc}",
             get_int(fd, SOL_SOCKET, SO_SNDBUF)?, get_int(fd, SOL_SOCKET, SO_RCVBUF)?);

    let buf = vec![0u8; 65536];
    let t0 = Instant::now();
    let mut left = total;
    while left > 0 {
        let n = left.min(buf.len());
        s.write_all(&buf[..n])?;
        left -= n;
    }
    let el = t0.elapsed();
    let (ti, len) = get_struct::<TcpInfo>(s.as_raw_fd(), IPPROTO_TCP, TCP_INFO)?;
    println!("rust: sent {total} bytes in {} ms; TCP_INFO ({len} of {} bytes):",
             el.as_millis(), std::mem::size_of::<TcpInfo>());
    println!("rust:   rtt={} us rttvar={} us min_rtt={} us snd_mss={} pmtu={}",
             ti.rtt, ti.rttvar, ti.min_rtt, ti.snd_mss, ti.pmtu);
    println!("rust:   snd_cwnd={} ssthresh={} total_retrans={} lost={} unacked={}",
             ti.snd_cwnd, ti.snd_ssthresh, ti.total_retrans, ti.lost, ti.unacked);
    println!("rust:   delivery_rate={:.1} Mbit/s bytes_acked={} wscale={}/{}",
             ti.delivery_rate as f64 * 8.0 / 1e6, ti.bytes_acked, ti.wscale & 15,
             ti.wscale >> 4);
    Ok(())
}

fn main() {
    let a: Vec<String> = env::args().collect();
    if a.len() < 4 {
        eprintln!("usage: tcpinfo HOST PORT BYTES [CC]");
        process::exit(2);
    }
    let r = run(&a[1], a[2].parse().unwrap_or(0), a[3].parse().unwrap_or(0),
                a.get(4).map(String::as_str));
    if let Err(e) = r {
        eprintln!("rust: {e}");
        process::exit(1);
    }
}
