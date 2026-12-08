// SPDX-License-Identifier: BSD-3-Clause
//! tcp_echo - blocking TCP echo server and client in Rust (std only).
//!
//!   tcp_echo server PORT [MAXCONN] | client HOST PORT MESSAGE
//!
//! std::net::TcpListener::bind("[::]:PORT") does not touch IPV6_V6ONLY, so the
//! socket is dual-stack because net.ipv6.bindv6only is 0 by default. std sets
//! SO_REUSEADDR on listeners itself and opens every socket with SOCK_CLOEXEC.
//! std has no signal API, and its accept() retries on EINTR, so this server
//! stops after MAXCONN clients instead of on SIGTERM (see X.11 for EINTR).
use std::io::{Read, Write};
use std::net::{Shutdown, TcpListener, TcpStream, ToSocketAddrs};
use std::{env, io, process};

fn server(port: &str, maxconn: usize) -> io::Result<()> {
    let ln = TcpListener::bind(format!("[::]:{port}"))?;
    println!("rust server: listening on {}", ln.local_addr()?);
    // incoming() is an endless iterator of accept() results
    for (served, conn) in ln.incoming().enumerate() {
        let mut c = conn?;
        let peer = c.peer_addr()?;
        let mapped = match peer.ip() {
            std::net::IpAddr::V6(v6) => v6.to_ipv4_mapped().is_some(),
            _ => false,
        };
        println!("rust server: connection from {peer}{}",
                 if mapped { " (IPv4-mapped)" } else { "" });
        let mut buf = [0u8; 4096];
        loop {
            match c.read(&mut buf) {
                Ok(0) => break, // EOF
                Ok(n) => c.write_all(&buf[..n])?, // write_all loops on short writes
                Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
                Err(e) => return Err(e),
            }
        }
        // c is dropped (closed) here
        if maxconn != 0 && served + 1 == maxconn {
            println!("rust server: done after {} connection(s)", served + 1);
            break;
        }
    }
    Ok(())
}

fn client(host: &str, port: &str, msg: &str) -> io::Result<()> {
    let port: u16 = port.parse().map_err(|_| io::Error::other("bad port"))?;
    // to_socket_addrs() calls getaddrinfo(); connect() tries each address
    let addrs: Vec<_> = (host, port).to_socket_addrs()?.collect();
    let mut s = TcpStream::connect(&addrs[..])?;
    println!("rust client: {} -> {}", s.local_addr()?, s.peer_addr()?);
    s.write_all(msg.as_bytes())?;
    s.shutdown(Shutdown::Write)?;
    let mut echo = String::new();
    s.read_to_string(&mut echo)?;
    println!("rust client: echo {:?} ({} bytes)", echo, echo.len());
    Ok(())
}

fn main() {
    let a: Vec<String> = env::args().collect();
    let r = match a.iter().map(String::as_str).collect::<Vec<_>>()[..] {
        [_, "server", port] => server(port, 0),
        [_, "server", port, n] => server(port, n.parse().unwrap_or(0)),
        [_, "client", host, port, msg] => client(host, port, msg),
        _ => {
            eprintln!("usage: tcp_echo server PORT [MAXCONN] | client HOST PORT MSG");
            process::exit(2);
        }
    };
    if let Err(e) = r {
        eprintln!("error: {e}");
        process::exit(1);
    }
}
