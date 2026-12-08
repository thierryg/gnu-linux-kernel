// SPDX-License-Identifier: GPL-2.0

//! kdt_rust_hello - the hello + parameters skeleton, in Rust.
//!
//! Built out of tree like any C module: the Makefile says
//! `obj-m := kdt_rust_hello.o` and Kbuild finds `kdt_rust_hello.rs`.

use kernel::prelude::*;

module! {
    type: KdtRustHello,
    name: "kdt_rust_hello",
    authors: ["Thierry GAYET"],
    description: "Hello world with parameters, in Rust",
    license: "GPL",
    params: {
        howmany: u32 {
            default: 1,
            description: "How many greetings",
        },
        loud: bool {
            default: false,
            description: "Shout the greeting",
        },
    },
}

struct KdtRustHello {
    greetings: KVec<u32>,
}

impl kernel::Module for KdtRustHello {
    fn init(_module: &'static ThisModule) -> Result<Self> {
        let n = module_parameters::howmany.value();
        let loud = module_parameters::loud.value();
        if n > 16 {
            pr_err!("howmany={} is too large\n", n);
            return Err(EINVAL);
        }
        let mut greetings = KVec::with_capacity(n as usize, GFP_KERNEL)?;
        for i in 0..n {
            if loud {
                pr_info!("({}) HELLO, WORLD\n", i);
            } else {
                pr_info!("({}) Hello, world\n", i);
            }
            greetings.push(i, GFP_KERNEL)?;
        }
        pr_info!("built in: {}\n", !cfg!(MODULE));
        Ok(KdtRustHello { greetings })
    }
}

impl Drop for KdtRustHello {
    fn drop(&mut self) {
        // Runs at rmmod: the equivalent of module_exit().
        pr_info!("Goodbye after {} greetings\n", self.greetings.len());
    }
}
