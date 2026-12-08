#!/usr/bin/python3
# SPDX-License-Identifier: BSD-3-Clause
"""asyncio_echo.py - TCP echo server with asyncio (streams API).

    asyncio_echo.py PORT

The event loop (asyncio.SelectorEventLoop on Linux) is built on the same
selectors.EpollSelector as selectors_echo.py; coroutines replace callbacks.
One thread, one CPU: the interpreter executes the Python code of every
connection in turn.
"""
import asyncio
import signal
import socket
import sys


async def handle(reader, writer):
    try:
        while data := await reader.read(65536):
            writer.write(data)
            await writer.drain()  # back-pressure: wait if the send buffer is full
    except ConnectionError:
        pass
    finally:
        writer.close()


async def main(port):
    # host=None: one socket per family (0.0.0.0 and ::), because asyncio sets
    # IPV6_V6ONLY=1 on every AF_INET6 listener it creates (no dual stack)
    server = await asyncio.start_server(handle, host=None, port=port,
                                        backlog=socket.SOMAXCONN)
    loop = asyncio.get_running_loop()
    stop = loop.create_future()
    loop.add_signal_handler(signal.SIGTERM, stop.set_result, None)
    print(f"py asyncio server ({type(loop).__name__}) on port {port}", flush=True)
    async with server:
        await stop


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: asyncio_echo.py PORT")
    asyncio.run(main(int(sys.argv[1])))
