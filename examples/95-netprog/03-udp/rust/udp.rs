// SPDX-License-Identifier: BSD-3-Clause
//! udp - UDP in Rust (std only): same commands as udp.c.
//!
//!   udp server PORT N | client HOST PORT MSG | mrecv GROUP PORT IFADDR N
//!   udp msend GROUP PORT IFADDR MSG | bsend BCAST PORT MSG
//!
//! std::net::UdpSocket wraps connect(), SO_BROADCAST, IP_ADD_MEMBERSHIP,
//! IP_MULTICAST_TTL/LOOP. It has no IP_MULTICAST_IF: binding the sender to
//! the interface's address has the same effect, because the IPv4 route lookup
//! of a multicast destination uses the device that owns the source address.
use std::net::{Ipv4Addr, SocketAddrV4, UdpSocket};
use std::time::Duration;
use std::{env, io, process};

fn receive(s: &UdpSocket, n: usize, echo: bool) -> io::Result<()> {
    s.set_read_timeout(Some(Duration::from_secs(5)))?;
    let mut buf = [0u8; 2048];
    for _ in 0..n {
        let (r, peer) = s.recv_from(&mut buf)?; // WouldBlock after the timeout
        println!("rust: {r} bytes from {peer}: {}", String::from_utf8_lossy(&buf[..r]));
        if echo {
            s.send_to(&buf[..r], peer)?;
        }
    }
    Ok(())
}

fn ip(s: &str) -> io::Result<Ipv4Addr> {
    s.parse().map_err(|_| io::Error::other(format!("bad address {s}")))
}

fn run(a: &[&str]) -> io::Result<()> {
    let port = |s: &str| s.parse::<u16>().unwrap_or(0);
    match a {
        ["server", p, n] => {
            let s = UdpSocket::bind(("0.0.0.0", port(p)))?;
            println!("rust: udp server on {}", s.local_addr()?);
            receive(&s, n.parse().unwrap_or(1), true)
        }
        ["client", host, p, msg] => {
            let s = UdpSocket::bind("0.0.0.0:0")?;
            s.connect((*host, port(p)))?; // connected UDP
            s.set_read_timeout(Some(Duration::from_secs(1)))?;
            s.send(msg.as_bytes())?;
            let mut buf = [0u8; 2048];
            match s.recv(&mut buf) {
                Ok(r) => println!("rust client: reply {:?} from {}",
                                  String::from_utf8_lossy(&buf[..r]), s.peer_addr()?),
                Err(e) => println!("rust client: {e}"),
            }
            Ok(())
        }
        ["mrecv", group, p, ifaddr, n] => {
            let s = UdpSocket::bind(("0.0.0.0", port(p)))?;
            s.join_multicast_v4(&ip(group)?, &ip(ifaddr)?)?; // IP_ADD_MEMBERSHIP
            println!("rust: joined {group} on {ifaddr}, port {p}");
            receive(&s, n.parse().unwrap_or(1), false)
        }
        ["msend", group, p, ifaddr, msg] => {
            let s = UdpSocket::bind(SocketAddrV4::new(ip(ifaddr)?, 0))?;
            s.set_multicast_ttl_v4(1)?;
            s.set_multicast_loop_v4(false)?;
            s.send_to(msg.as_bytes(), (ip(group)?, port(p)))?;
            println!("rust: sent {msg:?} to {group}:{p} via {ifaddr}");
            Ok(())
        }
        ["bsend", bcast, p, msg] => {
            let s = UdpSocket::bind("0.0.0.0:0")?;
            s.set_broadcast(true)?; // SO_BROADCAST, else EACCES
            s.send_to(msg.as_bytes(), (ip(bcast)?, port(p)))?;
            println!("rust: broadcast {msg:?} to {bcast}:{p}");
            Ok(())
        }
        _ => Err(io::Error::other("usage: see the comment at the top of udp.rs")),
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
