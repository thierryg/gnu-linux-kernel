// SPDX-License-Identifier: GPL-2.0

//! SDK template: a PCI driver in Rust for QEMU's `edu` device.
//!
//! The same device as the C template 20-pci-edu, written against the kernel
//! crate of 7.3 (`rust/kernel/pci.rs`, `rust/kernel/dma.rs`,
//! `samples/rust/rust_driver_pci.rs`). What Rust changes for a driver:
//!
//! - the BAR mapping is a typed object (`pci::Bar<'bound, SIZE>`) whose
//!   lifetime is tied to the binding: it cannot be used after unbind, and a
//!   constant register offset beyond `SIZE` is a compile-time error;
//! - every resource (BAR, regions, DMA buffer) is released by `Drop` in the
//!   right order: there is no error-path unwinding code to write;
//! - `probe()` returns the driver data; the core keeps it until unbind.
//!
//! The factorial unit and the DMA engine are polled here; the interrupt
//! abstractions (`pci::Device::alloc_irq_vectors`, `irq::Registration`) are
//! shown in the text of Part XII.

use kernel::{
    device::Core,
    dma::{Coherent, Device as _, DmaMask},
    io::Io,
    pci,
    prelude::*,
    time::{delay::fsleep, Delta},
};

const EDU_BAR_SIZE: usize = 0x100;
const REG_ID: usize = 0x00;
const REG_LIVENESS: usize = 0x04;
const REG_FACT: usize = 0x08;
const REG_STATUS: usize = 0x20;
const REG_DMA_SRC: usize = 0x80;
const REG_DMA_DST: usize = 0x88;
const REG_DMA_CNT: usize = 0x90;
const REG_DMA_CMD: usize = 0x98;
const STATUS_BUSY: u32 = 1 << 0;
const DMA_START: u64 = 1 << 0;
const DMA_FROM_DEV: u64 = 1 << 1;
const EDU_DEV_BUF: u64 = 0x40000;
const BUF_SIZE: usize = 4096;

type Bar0<'bound> = pci::Bar<'bound, EDU_BAR_SIZE>;

/// Per-device data, alive from `probe()` to unbind.
struct SdkRustPci<'bound> {
    pdev: &'bound pci::Device,
    bar: Bar0<'bound>,
    buf: Coherent<[u8]>,
}

impl SdkRustPci<'_> {
    /// Polls `cond` every 10 us for at most 100 ms.
    fn poll(&self, mut cond: impl FnMut(&Bar0<'_>) -> bool) -> Result {
        for _ in 0..10_000 {
            if cond(&self.bar) {
                return Ok(());
            }
            fsleep(Delta::from_micros(10));
        }
        Err(ETIMEDOUT)
    }

    fn factorial(&self, n: u32) -> Result<u32> {
        self.bar.write32(0, REG_STATUS); // no interrupt
        self.bar.write32(n, REG_FACT);
        self.poll(|bar| bar.read32(REG_STATUS) & STATUS_BUSY == 0)?;
        Ok(self.bar.read32(REG_FACT))
    }

    /// A 64-bit register as two 32-bit accesses: a `pci::Bar` only
    /// guarantees 4-byte alignment, so `write64()` is refused at compile time.
    fn write_u64(&self, value: u64, offset: usize) {
        self.bar.try_write32(value as u32, offset).ok();
        self.bar.try_write32((value >> 32) as u32, offset + 4).ok();
    }

    fn dma(&self, src: u64, dst: u64, len: usize, from_dev: bool) -> Result {
        self.write_u64(src, REG_DMA_SRC);
        self.write_u64(dst, REG_DMA_DST);
        self.write_u64(len as u64, REG_DMA_CNT);
        let cmd = DMA_START | if from_dev { DMA_FROM_DEV } else { 0 };
        self.bar.write32(cmd as u32, REG_DMA_CMD);
        self.poll(|bar| u64::from(bar.read32(REG_DMA_CMD)) & DMA_START == 0)
    }

    /// RAM -> device -> RAM through the coherent buffer.
    fn dma_roundtrip(&self) -> Result<bool> {
        let dma = self.buf.dma_address();
        // SAFETY: no DMA is in flight while the CPU writes the buffer.
        let b = unsafe { self.buf.as_mut() };
        for (i, v) in b[..BUF_SIZE / 2].iter_mut().enumerate() {
            *v = (i as u8).wrapping_mul(3);
        }
        b[BUF_SIZE / 2..].fill(0);
        self.dma(dma, EDU_DEV_BUF, BUF_SIZE / 2, false)?;
        self.dma(EDU_DEV_BUF, dma + (BUF_SIZE / 2) as u64, BUF_SIZE / 2, true)?;
        // SAFETY: the transfers are complete (the engine is idle).
        let b = unsafe { self.buf.as_ref() };
        Ok(b[..BUF_SIZE / 2] == b[BUF_SIZE / 2..])
    }
}

struct SdkRustPciDriver;

// `pci::Vendor` only names vendors known to include/linux/pci_ids.h, and
// QEMU's 0x1234 is not one of them: match the edu's class code instead
// (0x00ff00, "unclassified device") and check vendor/device in probe().
const EDU_VENDOR: u16 = 0x1234;
const EDU_DEVICE: u16 = 0x11e8;

kernel::pci_device_table!(
    PCI_TABLE,
    <SdkRustPciDriver as pci::Driver>::IdInfo,
    [(pci::DeviceId::from_class(0x00ff00, 0xffffff), ())]
);

impl pci::Driver for SdkRustPciDriver {
    type IdInfo = ();
    type Data<'bound> = SdkRustPci<'bound>;

    const ID_TABLE: pci::IdTable<Self::IdInfo> = &PCI_TABLE;

    fn probe<'bound>(
        pdev: &'bound pci::Device<Core<'_>>,
        _info: Option<&'bound Self::IdInfo>,
    ) -> impl PinInit<Self::Data<'bound>, Error> + 'bound {
        if pdev.vendor_id().as_raw() != EDU_VENDOR || pdev.device_id() != EDU_DEVICE {
            return Err(ENODEV); // another unclassified device: not ours
        }
        // Every `?` below returns the error; what was acquired is dropped.
        pdev.enable_device_mem()?;
        pdev.set_master();
        let bar = pdev.iomap_region_sized::<EDU_BAR_SIZE>(0, c"sdk_rust_pci")?;

        let id = bar.read32(REG_ID);
        bar.write32(0x1234_5678, REG_LIVENESS);
        if id & 0xff != 0xed || bar.read32(REG_LIVENESS) != !0x1234_5678u32 {
            dev_err!(pdev, "not an edu device (id {:#x})\n", id);
            return Err(ENODEV);
        }

        // SAFETY: no other DMA allocation or mapping runs for this device now.
        unsafe { pdev.dma_set_mask_and_coherent(DmaMask::new::<28>())? };
        let buf: Coherent<[u8]> = Coherent::zeroed_slice(pdev.as_ref(), BUF_SIZE, GFP_KERNEL)?;

        let this = SdkRustPci { pdev, bar, buf };
        dev_info!(
            pdev,
            "edu v{}.{} (rev {:#x}), coherent buffer at {:#x}\n",
            id >> 24,
            (id >> 16) & 0xff,
            pdev.revision_id(),
            this.buf.dma_address()
        );
        for n in [5u32, 10, 12] {
            dev_info!(pdev, "{}! = {}\n", n, this.factorial(n)?);
        }
        let ok = this.dma_roundtrip()?;
        dev_info!(pdev, "DMA round trip of {} bytes: {}\n", BUF_SIZE / 2,
                  if ok { "ok" } else { "MISMATCH" });
        if !ok {
            return Err(EIO);
        }
        Ok(this)
    }

    fn unbind<'bound>(pdev: &'bound pci::Device<Core<'_>>, this: Pin<&Self::Data<'bound>>) {
        // The device is still accessible here: quiesce it.
        this.bar.write32(0, REG_STATUS);
        dev_info!(pdev, "unbind\n");
    }
}

impl Drop for SdkRustPci<'_> {
    fn drop(&mut self) {
        // Runs after unbind(): the buffer, then the BAR, are released after this.
        dev_info!(self.pdev, "driver data dropped\n");
    }
}

kernel::module_pci_driver! {
    type: SdkRustPciDriver,
    name: "sdk_rust_pci",
    authors: ["Thierry GAYET"],
    description: "SDK template: Rust PCI driver for the QEMU edu device",
    license: "GPL",
}
