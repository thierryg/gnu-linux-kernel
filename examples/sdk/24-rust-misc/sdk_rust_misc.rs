// SPDX-License-Identifier: GPL-2.0

//! SDK template: a misc character device in Rust (/dev/sdk-rust-misc).
//!
//! Each open() creates a session (`SdkRustMisc`), freed by `Drop` at the
//! last close: write() appends to the session buffer (optionally converted
//! to upper case), read() returns it from the file position, ioctl() switches
//! the mode and returns statistics. Modeled on samples/rust/rust_misc_device.rs
//! (7.3 kernel crate: `miscdevice`, `iov`, `uaccess`, `sync::Mutex`).
//!
//! What Rust gives the driver writer here:
//! - `copy_to_user`/`copy_from_user` become `UserSliceReader/Writer` and
//!   `IovIter*`: lengths are checked, a short copy is an error value;
//! - the state can only be reached through `Mutex::lock()`: forgetting the
//!   lock does not compile;
//! - the session is freed exactly once, when the file is released.

use kernel::{
    device::Device,
    fs::{File, Kiocb},
    ioctl::{_IOC_SIZE, _IOR, _IOW},
    iov::{IovIterDest, IovIterSource},
    miscdevice::{MiscDevice, MiscDeviceOptions, MiscDeviceRegistration},
    new_mutex,
    prelude::*,
    sync::{aref::ARef, Mutex},
    uaccess::{UserSlice, UserSliceReader, UserSliceWriter},
};

/// ioctl numbers: the same encoding as C's _IOW/_IOR (see user/sdk_rust_misc_test.c).
const SDK_RUST_MISC_SET_UPPER: u32 = _IOW::<u32>(0xE7, 0);
const SDK_RUST_MISC_GET_STATS: u32 = _IOR::<[u64; 2]>(0xE7, 1);
const MAX_SIZE: usize = 64 * 1024;

module! {
    type: SdkRustMiscModule,
    name: "sdk_rust_misc",
    authors: ["Thierry GAYET"],
    description: "SDK template: misc character device in Rust",
    license: "GPL",
}

/// The module: owns the registration; dropping it (rmmod) deregisters.
#[pin_data]
struct SdkRustMiscModule {
    #[pin]
    _miscdev: MiscDeviceRegistration<SdkRustMisc>,
}

impl kernel::InPlaceModule for SdkRustMiscModule {
    fn init(_module: &'static ThisModule) -> impl PinInit<Self, Error> {
        let options = MiscDeviceOptions {
            name: c"sdk-rust-misc",
        };
        try_pin_init!(Self {
            _miscdev <- MiscDeviceRegistration::register(options),
        })
    }
}

/// Session state, protected by the mutex.
struct Inner {
    buffer: KVVec<u8>,
    upper: bool,
    bytes_in: u64,
    bytes_out: u64,
}

/// One open file.
#[pin_data(PinnedDrop)]
struct SdkRustMisc {
    #[pin]
    inner: Mutex<Inner>,
    dev: ARef<Device>,
}

#[vtable]
impl MiscDevice for SdkRustMisc {
    type Ptr = Pin<KBox<Self>>;

    /// open(): allocate the session; the pointer is stored in the file.
    fn open(_file: &File, misc: &MiscDeviceRegistration<Self>) -> Result<Pin<KBox<Self>>> {
        let dev = ARef::from(misc.device());
        dev_dbg!(dev, "open\n");
        KBox::try_pin_init(
            try_pin_init!(SdkRustMisc {
                inner <- new_mutex!(Inner {
                    buffer: KVVec::new(),
                    upper: false,
                    bytes_in: 0,
                    bytes_out: 0,
                }),
                dev: dev,
            }),
            GFP_KERNEL,
        )
    }

    /// read(): from the file position; 0 at the end (end of file).
    fn read_iter(mut kiocb: Kiocb<'_, Self::Ptr>, iov: &mut IovIterDest<'_>) -> Result<usize> {
        let me = kiocb.file();
        let mut inner = me.inner.lock();
        let Inner { buffer, bytes_out, .. } = &mut *inner;
        let n = iov.simple_read_from_buffer(kiocb.ki_pos_mut(), buffer)?;
        *bytes_out += n as u64;
        Ok(n)
    }

    /// write(): append; refuse to grow beyond MAX_SIZE.
    fn write_iter(kiocb: Kiocb<'_, Self::Ptr>, iov: &mut IovIterSource<'_>) -> Result<usize> {
        let me = kiocb.file();
        let mut inner = me.inner.lock();
        if inner.buffer.len() + iov.len() > MAX_SIZE {
            return Err(ENOSPC);
        }
        let start = inner.buffer.len();
        let n = iov.copy_from_iter_vec(&mut inner.buffer, GFP_KERNEL)?;
        if inner.upper {
            inner.buffer[start..].make_ascii_uppercase();
        }
        inner.bytes_in += n as u64;
        Ok(n)
    }

    /// ioctl(): unknown commands are ENOTTY, as in C.
    fn ioctl(me: Pin<&SdkRustMisc>, _file: &File, cmd: u32, arg: usize) -> Result<isize> {
        let size = _IOC_SIZE(cmd);
        let arg = UserPtr::from_addr(arg);
        match cmd {
            SDK_RUST_MISC_SET_UPPER => me.set_upper(UserSlice::new(arg, size).reader()),
            SDK_RUST_MISC_GET_STATS => me.get_stats(UserSlice::new(arg, size).writer()),
            _ => Err(ENOTTY),
        }
    }
}

impl SdkRustMisc {
    fn set_upper(&self, mut r: UserSliceReader) -> Result<isize> {
        let v = r.read::<u32>()?;
        if v > 1 {
            return Err(EINVAL);
        }
        self.inner.lock().upper = v == 1;
        Ok(0)
    }

    fn get_stats(&self, mut w: UserSliceWriter) -> Result<isize> {
        let stats = {
            let inner = self.inner.lock();
            [inner.bytes_in, inner.bytes_out]
        }; // lock released before touching user memory
        w.write(&stats)?;
        Ok(0)
    }
}

#[pinned_drop]
impl PinnedDrop for SdkRustMisc {
    /// release(): last close of the file.
    fn drop(self: Pin<&mut Self>) {
        let inner = self.inner.lock();
        dev_info!(self.dev, "session closed: {} bytes in, {} bytes out\n",
                  inner.bytes_in, inner.bytes_out);
    }
}
