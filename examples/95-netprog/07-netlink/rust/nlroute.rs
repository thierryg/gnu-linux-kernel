// SPDX-License-Identifier: BSD-3-Clause
//! nlroute - rtnetlink in Rust with raw FFI (netsys), no crate.
//!
//!   nlroute dump | monitor N
//!
//! The messages are parsed from a byte buffer with explicit offsets and
//! from_ne_bytes(): netlink is in host byte order (unlike IP headers), and
//! reading through slices avoids unaligned references to packed data.
//! The crates neli, netlink-packet-route (rtnetlink) and rtnetlink-tokio
//! package this.
use netsys::*;
use std::net::{Ipv4Addr, Ipv6Addr};
use std::os::fd::{AsRawFd, FromRawFd, OwnedFd};
use std::{env, io, mem, process};

const NLMSG_DONE: u16 = 3;
const NLMSG_ERROR: u16 = 2;
const RTM_NEWLINK: u16 = 16;
const RTM_DELLINK: u16 = 17;
const RTM_GETLINK: u16 = 18;
const RTM_NEWADDR: u16 = 20;
const RTM_GETADDR: u16 = 22;
const NLM_F_REQUEST: u16 = 1;
const NLM_F_DUMP: u16 = 0x300;
const IFLA_MTU: u16 = 4;
const IFLA_IFNAME: u16 = 3;
const IFA_ADDRESS: u16 = 1;
const RTMGRP_LINK: u32 = 1;
const RTMGRP_IPV4_IFADDR: u32 = 0x10;

fn u16_at(b: &[u8], o: usize) -> u16 { u16::from_ne_bytes([b[o], b[o + 1]]) }
fn u32_at(b: &[u8], o: usize) -> u32 {
    u32::from_ne_bytes(b[o..o + 4].try_into().unwrap())
}
fn align4(n: usize) -> usize { (n + 3) & !3 }

/// iterate over the rtattrs of buf: yields (type, value)
fn attrs(mut b: &[u8]) -> impl Iterator<Item = (u16, &[u8])> {
    std::iter::from_fn(move || {
        if b.len() < 4 {
            return None;
        }
        let (len, ty) = (u16_at(b, 0) as usize, u16_at(b, 2));
        if len < 4 || len > b.len() {
            return None;
        }
        let v = &b[4..len];
        b = &b[align4(len).min(b.len())..];
        Some((ty & 0x3fff, v)) // strip NLA_F_NESTED / NLA_F_NET_BYTEORDER
    })
}

/// print one message; returns false on NLMSG_DONE / NLMSG_ERROR
fn show(ty: u16, body: &[u8]) -> bool {
    match ty {
        NLMSG_DONE | NLMSG_ERROR => return false,
        RTM_NEWLINK | RTM_DELLINK => {
            // struct ifinfomsg: family u8, pad u8, type u16, index i32, flags u32,
            // change u32 = 16 bytes
            let (index, flags) = (u32_at(body, 4) as i32, u32_at(body, 8));
            let (mut name, mut mtu) = (String::from("?"), 0);
            for (t, v) in attrs(&body[16..]) {
                match t {
                    IFLA_IFNAME => {
                        name = String::from_utf8_lossy(&v[..v.len() - 1]).into()
                    }
                    IFLA_MTU => mtu = u32_at(v, 0),
                    _ => {}
                }
            }
            let kind = if ty == RTM_NEWLINK { "link" } else { "dellink" };
            let up = if flags & 1 != 0 { "UP" } else { "DOWN" };
            println!("rust {kind} {index}: {name} mtu {mtu} {up}");
        }
        RTM_NEWADDR => {
            // struct ifaddrmsg: family, prefixlen, flags, scope (u8), index u32
            let (family, plen, index) = (body[0], body[1], u32_at(body, 4));
            for (t, v) in attrs(&body[8..]) {
                if t != IFA_ADDRESS {
                    continue;
                }
                let ip = match (family, v.len()) {
                    (2, 4) => Ipv4Addr::new(v[0], v[1], v[2], v[3]).to_string(),
                    (10, 16) => {
                        Ipv6Addr::from(<[u8; 16]>::try_from(v).unwrap()).to_string()
                    }
                    _ => continue,
                };
                println!("rust addr {index}: {ip}/{plen}");
            }
        }
        _ => {}
    }
    true
}

fn open(groups: u32) -> io::Result<OwnedFd> {
    let fd = cvt(unsafe { socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE) })?;
    let fd = unsafe { OwnedFd::from_raw_fd(fd) };
    let sa = SockaddrNl { family: AF_NETLINK as u16, groups, ..Default::default() };
    let len = mem::size_of::<SockaddrNl>() as SockLen;
    cvt(unsafe { bind(fd.as_raw_fd(), (&sa as *const SockaddrNl).cast(), len) })?;
    Ok(fd)
}

/// receive datagrams and show their messages; stop after `max` or at DONE
fn recv_loop(fd: &OwnedFd, mut max: usize) -> io::Result<()> {
    let mut buf = vec![0u8; 32768];
    loop {
        let p = buf.as_mut_ptr().cast();
        let n = cvt(unsafe { recv(fd.as_raw_fd(), p, buf.len(), 0) })?;
        let mut b = &buf[..n as usize];
        while b.len() >= 16 {
            let (len, ty) = (u32_at(b, 0) as usize, u16_at(b, 4));
            if len < 16 || len > b.len() || !show(ty, &b[16..len]) {
                return Ok(());
            }
            max = max.saturating_sub(1);
            if max == 0 {
                return Ok(());
            }
            b = &b[align4(len).min(b.len())..];
        }
    }
}

fn dump() -> io::Result<()> {
    let fd = open(0)?;
    for (seq, ty) in [RTM_GETLINK, RTM_GETADDR].into_iter().enumerate() {
        // nlmsghdr (16 bytes) + struct rtgenmsg (1 byte, padded to 4)
        let h = NlMsgHdr { len: 20, ty, flags: NLM_F_REQUEST | NLM_F_DUMP,
                           seq: seq as u32 + 1, pid: 0 };
        let mut req = [0u8; 20];
        unsafe { std::ptr::write_unaligned(req.as_mut_ptr() as *mut NlMsgHdr, h) };
        req[16] = 0; // AF_UNSPEC: every family
        cvt(unsafe { send(fd.as_raw_fd(), req.as_ptr().cast(), req.len(), 0) })?;
        recv_loop(&fd, usize::MAX)?;
    }
    Ok(())
}

fn main() {
    let a: Vec<String> = env::args().skip(1).collect();
    let r = match a.iter().map(String::as_str).collect::<Vec<_>>()[..] {
        ["dump"] => dump(),
        ["monitor", n] => open(RTMGRP_LINK | RTMGRP_IPV4_IFADDR).and_then(|fd| {
            println!("rust monitor: waiting for {n} events");
            recv_loop(&fd, n.parse().unwrap_or(1))
        }),
        _ => Err(io::Error::other("usage: nlroute dump | monitor N")),
    };
    if let Err(e) = r {
        eprintln!("rust: {e}");
        process::exit(1);
    }
}
