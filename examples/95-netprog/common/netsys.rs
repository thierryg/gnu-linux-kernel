// SPDX-License-Identifier: BSD-3-Clause
//! netsys - the few Linux socket calls and structures that Rust's std does not
//! expose, declared by hand (x86_64 Linux, glibc). The `libc` crate provides
//! all of this; declaring it here keeps the examples free of any crate and
//! shows that there is no magic: std itself calls these same libc functions.
//! Every value comes from the C headers (<sys/socket.h>, <linux/tcp.h>,
//! <sys/epoll.h>, <linux/netlink.h>, <linux/if_packet.h>).
use std::ffi::{c_int, c_long, c_uint, c_void};
use std::io;
use std::os::fd::RawFd;

pub type SockLen = u32;

pub const AF_UNIX: c_int = 1;
pub const AF_INET: c_int = 2;
pub const AF_NETLINK: c_int = 16;
pub const AF_PACKET: c_int = 17;
pub const SOCK_STREAM: c_int = 1;
pub const SOCK_DGRAM: c_int = 2;
pub const SOCK_RAW: c_int = 3;
pub const SOCK_CLOEXEC: c_int = 0o2000000;
pub const SOL_SOCKET: c_int = 1;
pub const SO_REUSEADDR: c_int = 2;
pub const SO_SNDBUF: c_int = 7;
pub const SO_RCVBUF: c_int = 8;
pub const SO_KEEPALIVE: c_int = 9;
pub const SO_REUSEPORT: c_int = 15;
pub const SO_PEERCRED: c_int = 17;
pub const SCM_RIGHTS: c_int = 1;
pub const IPPROTO_ICMP: c_int = 1;
pub const IPPROTO_TCP: c_int = 6;
pub const TCP_NODELAY: c_int = 1;
pub const TCP_KEEPIDLE: c_int = 4;
pub const TCP_KEEPINTVL: c_int = 5;
pub const TCP_KEEPCNT: c_int = 6;
pub const TCP_INFO: c_int = 11;
pub const TCP_CONGESTION: c_int = 13;
pub const NETLINK_ROUTE: c_int = 0;
pub const ETH_P_ALL: u16 = 0x0003;
pub const MSG_NOSIGNAL: c_int = 0x4000;

extern "C" {
    pub fn socket(domain: c_int, ty: c_int, proto: c_int) -> c_int;
    pub fn bind(fd: c_int, addr: *const c_void, len: SockLen) -> c_int;
    pub fn listen(fd: c_int, backlog: c_int) -> c_int;
    pub fn setsockopt(fd: c_int, level: c_int, name: c_int, val: *const c_void,
                      len: SockLen) -> c_int;
    pub fn getsockopt(fd: c_int, level: c_int, name: c_int, val: *mut c_void,
                      len: *mut SockLen) -> c_int;
    pub fn send(fd: c_int, buf: *const c_void, len: usize, flags: c_int) -> isize;
    pub fn recv(fd: c_int, buf: *mut c_void, len: usize, flags: c_int) -> isize;
    pub fn sendmsg(fd: c_int, msg: *const MsgHdr, flags: c_int) -> isize;
    pub fn recvmsg(fd: c_int, msg: *mut MsgHdr, flags: c_int) -> isize;
    pub fn epoll_create1(flags: c_int) -> c_int;
    pub fn epoll_ctl(ep: c_int, op: c_int, fd: c_int, ev: *mut EpollEvent) -> c_int;
    pub fn epoll_wait(ep: c_int, evs: *mut EpollEvent, max: c_int, tmo: c_int) -> c_int;
    pub fn if_nametoindex(name: *const i8) -> c_uint;
    pub fn getpid() -> c_int;
    pub fn getuid() -> u32;
    pub fn sysconf(name: c_int) -> c_long;
    pub fn sendfile(out: c_int, inp: c_int, off: *mut i64, count: usize) -> isize;
}

/// Turn a -1 return into io::Error::last_os_error() (errno).
pub fn cvt<T: PartialOrd + Default>(r: T) -> io::Result<T> {
    if r < T::default() { Err(io::Error::last_os_error()) } else { Ok(r) }
}

pub fn set_int(fd: RawFd, level: c_int, name: c_int, v: c_int) -> io::Result<()> {
    let p = &v as *const c_int as *const c_void;
    cvt(unsafe { setsockopt(fd, level, name, p, 4) }).map(|_| ())
}

pub fn get_int(fd: RawFd, level: c_int, name: c_int) -> io::Result<c_int> {
    let mut v: c_int = 0;
    let mut len: SockLen = 4;
    let p = &mut v as *mut c_int as *mut c_void;
    cvt(unsafe { getsockopt(fd, level, name, p, &mut len) })?;
    Ok(v)
}

/// getsockopt() into any plain-old-data structure; returns the length the
/// kernel filled (it may be shorter than T on an older kernel).
pub fn get_struct<T: Default>(fd: RawFd, level: c_int, name: c_int)
                              -> io::Result<(T, SockLen)> {
    let mut v = T::default();
    let mut len = std::mem::size_of::<T>() as SockLen;
    let p = &mut v as *mut T as *mut c_void;
    cvt(unsafe { getsockopt(fd, level, name, p, &mut len) })?;
    Ok((v, len))
}

// ---- epoll (<sys/epoll.h>): the structure is packed on x86_64 only ----
pub const EPOLL_CLOEXEC: c_int = 0o2000000;
pub const EPOLL_CTL_ADD: c_int = 1;
pub const EPOLL_CTL_DEL: c_int = 2;
pub const EPOLL_CTL_MOD: c_int = 3;
pub const EPOLLIN: u32 = 0x001;
pub const EPOLLOUT: u32 = 0x004;
pub const EPOLLERR: u32 = 0x008;
pub const EPOLLHUP: u32 = 0x010;

#[repr(C, packed)]
#[derive(Clone, Copy, Default)]
pub struct EpollEvent {
    pub events: u32,
    pub data: u64,
}

// ---- struct msghdr / cmsghdr / iovec / ucred (<sys/socket.h>) ----
#[repr(C)]
pub struct IoVec {
    pub base: *mut c_void,
    pub len: usize,
}

#[repr(C)]
pub struct MsgHdr {
    pub name: *mut c_void,
    pub namelen: SockLen,
    pub iov: *mut IoVec,
    pub iovlen: usize,
    pub control: *mut c_void,
    pub controllen: usize,
    pub flags: c_int,
}

#[repr(C)]
pub struct CmsgHdr {
    pub len: usize,
    pub level: c_int,
    pub ty: c_int,
}

#[repr(C)]
#[derive(Default, Debug)]
pub struct Ucred {
    pub pid: i32,
    pub uid: u32,
    pub gid: u32,
}

// ---- struct tcp_info (<linux/tcp.h>), first 216 bytes (fields up to 5.x) ----
#[repr(C)]
#[derive(Default, Debug)]
pub struct TcpInfo {
    pub state: u8,
    pub ca_state: u8,
    pub retransmits: u8,
    pub probes: u8,
    pub backoff: u8,
    pub options: u8,
    pub wscale: u8, // snd_wscale:4 (low nibble), rcv_wscale:4
    pub flags: u8,  // delivery_rate_app_limited:1, fastopen_client_fail:2
    pub rto: u32,
    pub ato: u32,
    pub snd_mss: u32,
    pub rcv_mss: u32,
    pub unacked: u32,
    pub sacked: u32,
    pub lost: u32,
    pub retrans: u32,
    pub fackets: u32,
    pub last_data_sent: u32,
    pub last_ack_sent: u32,
    pub last_data_recv: u32,
    pub last_ack_recv: u32,
    pub pmtu: u32,
    pub rcv_ssthresh: u32,
    pub rtt: u32,
    pub rttvar: u32,
    pub snd_ssthresh: u32,
    pub snd_cwnd: u32,
    pub advmss: u32,
    pub reordering: u32,
    pub rcv_rtt: u32,
    pub rcv_space: u32,
    pub total_retrans: u32,
    pub pacing_rate: u64,
    pub max_pacing_rate: u64,
    pub bytes_acked: u64,
    pub bytes_received: u64,
    pub segs_out: u32,
    pub segs_in: u32,
    pub notsent_bytes: u32,
    pub min_rtt: u32,
    pub data_segs_in: u32,
    pub data_segs_out: u32,
    pub delivery_rate: u64,
    pub busy_time: u64,
    pub rwnd_limited: u64,
    pub sndbuf_limited: u64,
    pub delivered: u32,
    pub delivered_ce: u32,
    pub bytes_sent: u64,
    pub bytes_retrans: u64,
}

// ---- netlink (<linux/netlink.h>, <linux/rtnetlink.h>) ----
#[repr(C)]
#[derive(Default)]
pub struct SockaddrNl {
    pub family: u16,
    pub pad: u16,
    pub pid: u32,
    pub groups: u32,
}

#[repr(C)]
#[derive(Default, Clone, Copy)]
pub struct NlMsgHdr {
    pub len: u32,
    pub ty: u16,
    pub flags: u16,
    pub seq: u32,
    pub pid: u32,
}

// ---- AF_PACKET (<linux/if_packet.h>) ----
#[repr(C)]
#[derive(Default)]
pub struct SockaddrLl {
    pub family: u16,
    pub protocol: u16, // network byte order
    pub ifindex: c_int,
    pub hatype: u16,
    pub pkttype: u8,
    pub halen: u8,
    pub addr: [u8; 8],
}
