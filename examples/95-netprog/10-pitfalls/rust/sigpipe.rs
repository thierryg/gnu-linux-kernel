// SPDX-License-Identifier: BSD-3-Clause
//! sigpipe - write twice to a TCP peer that has closed, from Rust.
//!
//!   sigpipe HOST PORT
//!
//! The Rust runtime sets SIGPIPE to SIG_IGN before main() (unless the binary
//! opts out with the unstable `-Zon-broken-pipe`), so the second write
//! returns an io::Error of kind BrokenPipe instead of killing the process.
use std::io::Write;
use std::net::TcpStream;
use std::time::Duration;
use std::{env, thread};

fn main() {
    let a: Vec<String> = env::args().collect();
    if a.len() != 3 {
        eprintln!("usage: sigpipe HOST PORT");
        std::process::exit(2);
    }
    let mut s = TcpStream::connect((a[1].as_str(), a[2].parse::<u16>().unwrap_or(0)))
        .expect("connect");
    thread::sleep(Duration::from_millis(100));
    for i in 1..=2 {
        match s.write(b"x") {
            Ok(n) => println!("rust: write {i}: {n} byte(s)"),
            Err(e) => println!("rust: write {i}: {e} (kind {:?})", e.kind()),
        }
        thread::sleep(Duration::from_millis(100));
    }
}
