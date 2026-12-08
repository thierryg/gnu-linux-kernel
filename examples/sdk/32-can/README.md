<!-- SPDX-License-Identifier: BSD-3-Clause -->
# 32-can: CAN controller driver (CAN device framework)

`sdkcan.c` registers `sdkcan0..N` (`alloc_candev()`, `register_candev()`) on a virtual bus:
bit-timing constants + clock (the framework computes the timing from `ip link set ... type
can bitrate`), `open_candev()`, TX with `can_put_echo_skb()` and completion after the real
frame duration (`can_get_echo_skb()`), RX with `alloc_can_skb()` + `netif_rx()`, ACK errors
with `alloc_can_err_skb()`, error counters, `can_change_state()` (warning, passive),
`can_bus_off()`, restart, berr-counter. `user/can_test.c` is a SocketCAN test (echo,
filters); `test.sh` also uses can-utils.

For real hardware: one or more TX mailboxes (`alloc_candev(priv, n)`), NAPI for RX
(`can_rx_offload` helps), read the controller's error counters and state in the IRQ, CAN FD
via `can.fd.data_bittiming_const`. Reference drivers: `flexcan`, `m_can`, `mcp251xfd`.
