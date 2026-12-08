# Makefile - build the PDF, the lab image, run the lab, lint the scripts.
#
#   make pdf            docs/gnu-linux-kernel.pdf from docs/gnu-linux-kernel.md
#   make lab-image      the Docker image: tools + kernel $(KERNEL_VERSION) built in /opt/linux
#   make lab            run every example in the image and its VM -> results/*.txt
#   make lab EX="40-chardev 90-net"   only these examples
#   make shell          interactive shell in the image (then: lab/vm.sh sh)
#   make lint           shellcheck the scripts
#   make clean
# SPDX-License-Identifier: BSD-3-Clause

KERNEL_VERSION ?= 7.3.8
IMAGE ?= lab/kernel:7.3
DOCKER ?= docker
EX ?=
# /dev/kvm makes the VM fast; without it QEMU emulates the CPU (slow but works)
KVM := $(shell test -w /dev/kvm && echo --device /dev/kvm)

all: pdf

pdf:
	sh docs/build-pdf.sh

lab-image:
	$(DOCKER) build --build-arg KERNEL_VERSION=$(KERNEL_VERSION) -t $(IMAGE) lab

# Sources are streamed into the container with tar and results/ streamed back.
lab:
	tar cf - lab examples \
	  | $(DOCKER) run --rm -i $(KVM) $(IMAGE) \
	      sh -c 'tar xf - && sh lab/run-all.sh $(EX) >&2; s=$$?; tar cf - results; exit $$s' \
	  | tar xf -

shell:
	$(DOCKER) run --rm -it $(KVM) -v $(CURDIR):/src:ro $(IMAGE) \
	  sh -c 'cp -a /src/lab /src/examples /work/ && exec bash'

lint:
	shellcheck -s sh -S warning lab/*.sh docs/build-pdf.sh examples/*/run.sh

clean:
	rm -f docs/gnu-linux-kernel.pdf docs/gnu-linux-kernel.html
	rm -rf docs/diagrams/*.svg docs/build

.PHONY: all pdf lab-image lab shell lint clean
