# SPDX-License-Identifier: BSD-3-Clause
# Build every example of Part X into bin/{c,cpp,go,rust}/ with warnings on,
# then check the Go (go vet, gofmt) and Python (py_compile) sources.
#   make            everything
#   make c cpp go rust python
# Offline: Go uses only the standard library; the Rust crates of the tokio
# example are vendored in 02-concurrent/rust-tokio/vendor.

CC      ?= gcc
CXX     ?= g++
CFLAGS  := -O2 -g -Wall -Wextra
CXXFLAGS:= -O2 -g -Wall -Wextra -std=c++20
GO      ?= go
CARGO   ?= cargo
PY      ?= /usr/bin/python3
B       := bin
export GOTOOLCHAIN := local
export GOFLAGS := -mod=mod
export CARGO_NET_OFFLINE := true

C_PROGS := 01-tcp-echo/c/tcp_echo 02-concurrent/c/epoll_echo 03-udp/c/udp \
	03-udp/c/udp_batch 04-unix/c/unixsock 05-sockopt/c/tcpinfo \
	05-sockopt/c/reuseport 06-raw/c/ping 06-raw/c/sniff 07-netlink/c/nl_route \
	08-zerocopy/c/zc 10-pitfalls/c/pitfalls
CPP_PROGS := 01-tcp-echo/cpp/tcp_echo 05-sockopt/cpp/tcpinfo 10-pitfalls/cpp/sigpipe
# Go: one main package per directory -> binary name
GO_PROGS := 01-tcp-echo/go:tcp_echo 02-concurrent/go:echo_server 03-udp/go:udp \
	04-unix/go:unixsock 05-sockopt/go:tcpinfo 05-sockopt/go-reuseport:reuseport \
	06-raw/go:raw 07-netlink/go:nlroute 08-zerocopy/go:gocopy 10-pitfalls/go:sigpipe
RUST_BINS := tcp_echo thread_echo epoll_echo udp unixsock tcpinfo raw nlroute \
	filesend sigpipe

.PHONY: all c cpp go rust python clean
all: c cpp go rust python

c: $(B)/loadgen
	@mkdir -p $(B)/c
	@for p in $(C_PROGS); do \
		echo "gcc $(CFLAGS) $$p.c"; \
		$(CC) $(CFLAGS) -o $(B)/c/$$(basename $$p) $$p.c || exit 1; \
	done
	$(CC) $(CFLAGS) -o $(B)/c/mnl_route 07-netlink/c/mnl_route.c -lmnl
	$(CC) $(CFLAGS) -o $(B)/c/uring_echo 08-zerocopy/c/uring_echo.c -luring

$(B)/loadgen: 09-perf/loadgen.c common/netutil.h
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -pthread -o $@ $<

cpp:
	@mkdir -p $(B)/cpp
	@for p in $(CPP_PROGS); do \
		echo "g++ $(CXXFLAGS) $$p.cpp"; \
		$(CXX) $(CXXFLAGS) -o $(B)/cpp/$$(basename $$p) $$p.cpp || exit 1; \
	done
	$(CXX) $(CXXFLAGS) -o $(B)/cpp/asio_echo 02-concurrent/cpp/asio_echo.cpp -pthread
	$(CXX) $(CXXFLAGS) -o $(B)/cpp/udp 03-udp/cpp/udp.cpp -pthread
	$(CXX) $(CXXFLAGS) -o $(B)/cpp/libnl_route 07-netlink/cpp/libnl_route.cpp \
		$$(pkg-config --cflags --libs libnl-route-3.0)

go:
	@mkdir -p $(B)/go
	@for p in $(GO_PROGS); do \
		echo "go build -o $(B)/go/$${p#*:} ./$${p%%:*}"; \
		$(GO) build -o $(B)/go/$${p#*:} ./$${p%%:*} || exit 1; \
	done
	$(GO) vet ./...
	@test -z "$$(gofmt -l .)" || { echo "gofmt: $$(gofmt -l .)"; exit 1; }

rust:
	@mkdir -p $(B)/rust
	$(CARGO) build --release --offline --target-dir target
	# from its own directory, so that cargo finds .cargo/config.toml (vendor/)
	cd 02-concurrent/rust-tokio && $(CARGO) build --release --offline \
		--target-dir ../../target
	@for b in $(RUST_BINS) tokio_echo; do cp target/release/$$b $(B)/rust/; done

python:
	$(PY) -m py_compile $$(find . -name '*.py' -not -path './target/*')
	@echo "python: $$(find . -name '*.py' -not -path './target/*' | wc -l) files" \
		"compiled"

clean:
	rm -rf $(B) target
	find . -name __pycache__ -prune -exec rm -rf {} +
