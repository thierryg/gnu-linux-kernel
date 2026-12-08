# SPDX-License-Identifier: BSD-3-Clause
# sitecustomize.py - make BCC 0.31 work with 7.x kernel headers.
# Since 7.0 the kernel is built with -fms-extensions (CONFIG_CC_MS_EXTENSIONS): headers
# embed anonymous structs by tag ("struct __filename_head;" in struct filename), which
# plain clang ignores ("declaration does not declare anything"), breaking static_asserts
# and member accesses. BCC compiles its programs against these headers at run time, so
# every BPF() object gets the same flags as the kernel build. Python imports this file
# at startup when its directory is on PYTHONPATH:
#   PYTHONPATH=/path/to/bcc biolatency-bpfcc
import importlib.abc
import importlib.machinery
import sys

FLAGS = ['-fms-extensions', '-Wno-microsoft-anon-tag']


def patch(bcc):
    init = bcc.BPF.__init__

    def init_ms(self, *args, cflags=None, **kwargs):
        return init(self, *args, cflags=list(cflags or []) + FLAGS, **kwargs)
    bcc.BPF.__init__ = init_ms


class Hook(importlib.abc.MetaPathFinder):
    """Patch bcc when (and only if) a program imports it."""

    def find_spec(self, name, path, target=None):
        if name != 'bcc':
            return None
        sys.meta_path.remove(self)
        spec = importlib.machinery.PathFinder.find_spec(name, path)
        if spec is None:
            return None
        exec_module = spec.loader.exec_module

        def exec_and_patch(module):
            exec_module(module)
            patch(module)
        spec.loader.exec_module = exec_and_patch
        return spec


sys.meta_path.insert(0, Hook())
