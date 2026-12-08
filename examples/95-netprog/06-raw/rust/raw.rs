// SPDX-License-Identifier: BSD-3-Clause
//! raw - ICMP ping socket and AF_PACKET sniffer in Rust (std + netsys FFI).
//!
//!   raw ping HOST COUNT | sniff IFNAME COUNT
//!
//! A ping socket (SOCK_DGRAM, IPPROTO_ICMP) is a datagram socket: once
//! created through FFI, std's UdpSocket can own it (FromRawFd) and its
//! send_to/recv_from/set_read_timeout work unchanged. The AF_PACKET socket is
//! wrapped in OwnedFd and read with recv() through FFI.
use netsys::*;
use std::net::{Ipv4Addr, UdpSocket};
use std::os::fd::{AsRawFd, FromRawFd, OwnedFd};
use std::time::{Duration, Instant};
use std::{env, io, process};

fn ping(host: &str, count: u16) -> io::Result<()> {
    let fd = unsafe { socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_ICMP) };
    if fd < 0 {
        let e = io::Error::last_os_error();
        println!("rust ping dgram: socket: {e} (uid {})", unsafe { getuid() });
        return Ok(());
    }
    let s = unsafe { UdpSocket::from_raw_fd(fd) };
    s.set_read_timeout(Some(Duration::from_secs(1)))?;
    let dst: Ipv4Addr = host.parse().map_err(|_| io::Error::other("bad address"))?;
    let mut buf = [0u8; 1500];
    for seq in 1..=count {
        let mut m = [0u8; 64];
        m[0] = 8; // ICMP_ECHO; id and checksum are filled in by the kernel
        m[6..8].copy_from_slice(&seq.to_be_bytes());
        m[8..28].copy_from_slice(b"netprog ping payload");
        let t0 = Instant::now();
        s.send_to(&m, (dst, 0))?;
        loop {
            match s.recv_from(&mut buf) {
                Ok((n, _)) if buf[0] == 0 && buf[6..8] == seq.to_be_bytes() => {
                    let id = u16::from_be_bytes([buf[4], buf[5]]);
                    println!("rust ping dgram: {n} bytes from {host}: id={id} seq={seq} \
                              time={:.3} ms", t0.elapsed().as_secs_f64() * 1e3);
                    break;
                }
                Ok(_) => continue,
                Err(e) => {
                    println!("rust ping dgram: seq {seq}: {e}");
                    break;
                }
            }
        }
    }
    Ok(())
}

fn sniff(ifname: &str, count: usize) -> io::Result<()> {
    let proto = ETH_P_ALL.to_be();
    let fd = cvt(unsafe { socket(AF_PACKET, SOCK_RAW | SOCK_CLOEXEC, proto as i32) })?;
    let fd = unsafe { OwnedFd::from_raw_fd(fd) };
    let name = std::ffi::CString::new(ifname)?;
    let ll = SockaddrLl { family: AF_PACKET as u16, protocol: proto,
                          ifindex: unsafe { if_nametoindex(name.as_ptr()) } as i32,
                          ..Default::default() };
    let len = std::mem::size_of::<SockaddrLl>() as SockLen;
    cvt(unsafe { bind(fd.as_raw_fd(), (&ll as *const SockaddrLl).cast(), len) })?;
    // SO_RCVTIMEO = 20 takes a struct timeval {tv_sec: i64, tv_usec: i64}
    let tv: [i64; 2] = [3, 0];
    cvt(unsafe { setsockopt(fd.as_raw_fd(), SOL_SOCKET, 20, tv.as_ptr().cast(), 16) })?;
    let mut f = [0u8; 2048];
    for _ in 0..count {
        let n = unsafe { recv(fd.as_raw_fd(), f.as_mut_ptr().cast(), f.len(), 0) };
        if n < 14 {
            break;
        }
        let mac = |b: &[u8]| b.iter().map(|x| format!("{x:02x}")).collect::<Vec<_>>()
                                  .join(":");
        let ty = u16::from_be_bytes([f[12], f[13]]);
        print!("rust {} > {} type 0x{ty:04x} len {n}", mac(&f[6..12]), mac(&f[0..6]));
        if ty == 0x0800 {
            let ip = |o: usize| Ipv4Addr::new(f[o], f[o + 1], f[o + 2], f[o + 3]);
            print!(": IPv4 {} > {} proto {} ttl {}", ip(26), ip(30), f[23], f[22]);
        }
        println!();
    }
    Ok(())
}

fn main() {
    let a: Vec<String> = env::args().skip(1).collect();
    let r = match a.iter().map(String::as_str).collect::<Vec<_>>()[..] {
        ["ping", host, n] => ping(host, n.parse().unwrap_or(1)),
        ["sniff", ifname, n] => sniff(ifname, n.parse().unwrap_or(1)),
        _ => Err(io::Error::other("usage: raw ping HOST COUNT | sniff IFNAME COUNT")),
    };
    if let Err(e) = r {
        eprintln!("rust: {e}");
        process::exit(1);
    }
}
