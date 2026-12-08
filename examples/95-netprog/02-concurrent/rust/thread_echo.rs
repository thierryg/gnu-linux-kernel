// SPDX-License-Identifier: BSD-3-Clause
//! thread_echo - concurrent TCP echo server, one OS thread per connection (std).
//!
//!   thread_echo PORT
//!
//! The simplest concurrent design: blocking sockets, one thread each
//! (clone3() per connection, 2 MiB of virtual stack per thread by default).
//! It scales to thousands of connections, not to hundreds of thousands.
use std::io::{Read, Write};
use std::net::{TcpListener, TcpStream};
use std::{env, process, thread};

fn handle(mut c: TcpStream) {
    let mut buf = vec![0u8; 65536];
    loop {
        match c.read(&mut buf) {
            Ok(0) | Err(_) => return, // EOF or error: drop closes the socket
            Ok(n) => {
                if c.write_all(&buf[..n]).is_err() {
                    return;
                }
            }
        }
    }
}

fn main() {
    let port = env::args().nth(1).unwrap_or_else(|| {
        eprintln!("usage: thread_echo PORT");
        process::exit(2)
    });
    let ln = TcpListener::bind(format!("[::]:{port}")).unwrap_or_else(|e| {
        eprintln!("bind: {e}");
        process::exit(1)
    });
    println!("rust thread server on {}", ln.local_addr().unwrap());
    for c in ln.incoming().flatten() {
        // a smaller stack than the 2 MiB default: echo needs little
        thread::Builder::new()
            .stack_size(128 * 1024)
            .spawn(move || handle(c))
            .expect("spawn");
    }
}
