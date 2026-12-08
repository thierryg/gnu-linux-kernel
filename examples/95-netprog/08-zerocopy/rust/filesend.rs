// SPDX-License-Identifier: BSD-3-Clause
//! filesend - a file over TCP from Rust: std::io::copy, or sendfile(2) by hand.
//!
//!   filesend HOST PORT FILE [copy|sendfile]
//!
//! On Linux std::io::copy is specialized (library/std/src/sys/pal/unix/
//! kernel_copy.rs): file -> file uses copy_file_range(), and pipes use
//! splice(). File -> socket does NOT use sendfile(): safe_kernel_copy()
//! refuses it, because sendfile() leaves references to the page cache in
//! the socket buffer, so a later write to the file could change bytes that
//! io::copy had already "written". std falls back to read/send, 8 KiB at a
//! time. If you accept that semantics, call sendfile() yourself.
use netsys as ns;
use std::fs::File;
use std::io::{self, Read};
use std::net::{Shutdown, TcpStream};
use std::os::fd::AsRawFd;
use std::time::Instant;
use std::{env, process};

fn send_file(f: &File, s: &TcpStream) -> io::Result<u64> {
    let mut total = 0u64;
    loop {
        // off = NULL: use and advance the file offset
        let n = ns::cvt(unsafe {
            ns::sendfile(s.as_raw_fd(), f.as_raw_fd(), std::ptr::null_mut(), 1 << 30)
        })?;
        if n == 0 {
            return Ok(total);
        }
        total += n as u64;
    }
}

fn main() {
    let a: Vec<String> = env::args().collect();
    if a.len() < 4 {
        eprintln!("usage: filesend HOST PORT FILE [copy|sendfile]");
        process::exit(2);
    }
    let mode = a.get(4).map(String::as_str).unwrap_or("copy");
    let r = (|| -> io::Result<()> {
        let mut f = File::open(&a[3])?;
        let mut s = TcpStream::connect((a[1].as_str(), a[2].parse().unwrap_or(0)))?;
        let t0 = Instant::now();
        let n = match mode {
            "sendfile" => send_file(&f, &s)?,
            _ => io::copy(&mut f, &mut s)?,
        };
        s.shutdown(Shutdown::Write)?;
        s.read(&mut [0u8; 1])?; // the sink closes when it has everything
        let how = if mode == "sendfile" { "sendfile(2)" } else { "io::copy file -> TCP" };
        println!("rust send: {n} bytes in {:.1} ms ({how})",
                 t0.elapsed().as_secs_f64() * 1e3);
        Ok(())
    })();
    if let Err(e) = r {
        eprintln!("rust: {e}");
        process::exit(1);
    }
}
