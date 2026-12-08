// SPDX-License-Identifier: BSD-3-Clause
//! tokio_echo - TCP echo server on tokio (async Rust), crates vendored.
//!
//!   tokio_echo PORT [WORKERS]
//!
//! tokio's reactor is mio, i.e. epoll (edge-triggered); its scheduler runs
//! tasks on WORKERS threads (default: one per CPU) with work stealing. Each
//! connection is a task: an `async fn` compiled into a state machine that
//! is polled when its socket becomes ready, much like a Go goroutine but
//! without a separate stack.
use std::env;
use tokio::io::{AsyncReadExt, AsyncWriteExt};
use tokio::net::TcpListener;

async fn serve(port: u16) -> std::io::Result<()> {
    let ln = TcpListener::bind(("::", port)).await?;
    println!("rust tokio server on {}", ln.local_addr()?);
    loop {
        let (mut s, _) = ln.accept().await?;
        tokio::spawn(async move { // one task per connection
            let mut buf = vec![0u8; 65536];
            loop {
                match s.read(&mut buf).await {
                    Ok(0) | Err(_) => return, // EOF or error: s is dropped, closed
                    Ok(n) => {
                        if s.write_all(&buf[..n]).await.is_err() {
                            return;
                        }
                    }
                }
            }
        });
    }
}

fn main() -> std::io::Result<()> {
    let a: Vec<String> = env::args().collect();
    let port = a.get(1).and_then(|p| p.parse().ok()).unwrap_or(7000);
    let workers = a.get(2).and_then(|w| w.parse().ok())
        .unwrap_or_else(|| std::thread::available_parallelism().map_or(1, |n| n.get()));
    // no #[tokio::main]: that macro needs the tokio-macros crate (and syn)
    tokio::runtime::Builder::new_multi_thread()
        .worker_threads(workers)
        .enable_io()
        .build()?
        .block_on(serve(port))
}
