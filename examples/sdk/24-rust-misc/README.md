<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 24-rust-misc: misc character device in Rust

`sdk_rust_misc.rs`: `MiscDeviceRegistration` owned by the module (`InPlaceModule`), one
session object per `open()` (`Pin<KBox<Self>>`, freed by `PinnedDrop` at release),
`read_iter`/`write_iter` with `IovIter*`, `ioctl` with `_IOW/_IOR` numbers decoded through
`UserSlice` readers/writers, a `Mutex<Inner>` guarding the state. `user/sdk_rust_misc_test.c`
shows that the user ABI is the same as for the C template 01-template-misc.

For a device-backed driver, create the registration in the bus driver's probe and reach
the device data from `open()` through the registration.
