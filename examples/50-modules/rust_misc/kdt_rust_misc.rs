// SPDX-License-Identifier: GPL-2.0

//! kdt_rust_misc - the Rust twin of kdt_cmisc.c.
//!
//! A misc device whose every open() gets private state: an i32 (ioctl
//! GET/SET) and a byte buffer (write replaces it, read returns it),
//! protected by a mutex. Compare with ../cmisc/kdt_cmisc.c: no kfree(),
//! no mutex_destroy(), no release(): dropping `KdtMisc` frees everything,
//! and the lock guard cannot be forgotten.

use kernel::{
    device::Device,
    fs::{File, Kiocb},
    ioctl::{_IO, _IOC_SIZE, _IOR, _IOW},
    iov::{IovIterDest, IovIterSource},
    miscdevice::{MiscDevice, MiscDeviceOptions, MiscDeviceRegistration},
    new_mutex,
    prelude::*,
    sync::{aref::ARef, Mutex},
    uaccess::{UserSlice, UserSliceReader, UserSliceWriter},
};

// Same numbers as cmisc/kdt_misc_ioctl.h
const KDT_MISC_HELLO: u32 = _IO('K' as u32, 0x80);
const KDT_MISC_GET_VALUE: u32 = _IOR::<i32>('K' as u32, 0x81);
const KDT_MISC_SET_VALUE: u32 = _IOW::<i32>('K' as u32, 0x82);
const KDT_MISC_MAX: usize = 4096;

module! {
    type: KdtRustMiscModule,
    name: "kdt_rust_misc",
    authors: ["Thierry GAYET"],
    description: "Rust misc device, twin of kdt_cmisc",
    license: "GPL",
}

#[pin_data]
struct KdtRustMiscModule {
    #[pin]
    _miscdev: MiscDeviceRegistration<KdtMisc>,
}

impl kernel::InPlaceModule for KdtRustMiscModule {
    fn init(_module: &'static ThisModule) -> impl PinInit<Self, Error> {
        pr_info!("registering /dev/kdt-rust-misc\n");
        let options = MiscDeviceOptions {
            name: c"kdt-rust-misc",
        };
        try_pin_init!(Self {
            _miscdev <- MiscDeviceRegistration::register(options),
        })
    }
}

struct Inner {
    value: i32,
    buffer: KVVec<u8>,
}

#[pin_data(PinnedDrop)]
struct KdtMisc {
    #[pin]
    inner: Mutex<Inner>,
    dev: ARef<Device>,
}

#[vtable]
impl MiscDevice for KdtMisc {
    type Ptr = Pin<KBox<Self>>;

    fn open(_file: &File, misc: &MiscDeviceRegistration<Self>) -> Result<Pin<KBox<Self>>> {
        let dev = ARef::from(misc.device());
        dev_info!(dev, "open\n");
        KBox::try_pin_init(
            try_pin_init!(KdtMisc {
                inner <- new_mutex!(Inner {
                    value: 0,
                    buffer: KVVec::new(),
                }),
                dev: dev,
            }),
            GFP_KERNEL,
        )
    }

    fn read_iter(mut kiocb: Kiocb<'_, Self::Ptr>, iov: &mut IovIterDest<'_>) -> Result<usize> {
        let me = kiocb.file();
        let inner = me.inner.lock();
        iov.simple_read_from_buffer(kiocb.ki_pos_mut(), &inner.buffer)
    }

    fn write_iter(mut kiocb: Kiocb<'_, Self::Ptr>, iov: &mut IovIterSource<'_>) -> Result<usize> {
        if iov.len() > KDT_MISC_MAX {
            return Err(EFBIG);
        }
        let me = kiocb.file();
        let mut inner = me.inner.lock();
        inner.buffer.clear();
        let len = iov.copy_from_iter_vec(&mut inner.buffer, GFP_KERNEL)?;
        *kiocb.ki_pos_mut() = 0;
        Ok(len)
    }

    fn ioctl(me: Pin<&KdtMisc>, _file: &File, cmd: u32, arg: usize) -> Result<isize> {
        let size = _IOC_SIZE(cmd);
        let uptr = UserPtr::from_addr(arg);
        match cmd {
            KDT_MISC_HELLO => {
                dev_info!(me.dev, "hello from Rust\n");
                Ok(0)
            }
            KDT_MISC_GET_VALUE => me.get_value(UserSlice::new(uptr, size).writer()),
            KDT_MISC_SET_VALUE => me.set_value(UserSlice::new(uptr, size).reader()),
            _ => Err(ENOTTY),
        }
    }
}

impl KdtMisc {
    fn set_value(&self, mut reader: UserSliceReader) -> Result<isize> {
        let v = reader.read::<i32>()?;
        self.inner.lock().value = v;
        Ok(0)
    }

    fn get_value(&self, mut writer: UserSliceWriter) -> Result<isize> {
        let v = self.inner.lock().value; // guard dropped at end of statement
        writer.write::<i32>(&v)?;
        Ok(0)
    }
}

#[pinned_drop]
impl PinnedDrop for KdtMisc {
    fn drop(self: Pin<&mut Self>) {
        dev_info!(self.dev, "release\n");
    }
}
