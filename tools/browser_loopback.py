"""Opt-in development bridge for one fixed loopback Judas TCP endpoint.

Python 3.11+ and websockets 16. One binary WebSocket message carries exactly
one complete TCP frame, including its network-order length. No session logic.
"""
import argparse
import asyncio
from http import HTTPStatus

from websockets.asyncio.server import ServerConnection, serve
from websockets.exceptions import ConnectionClosed

HOST = "127.0.0.1"
PATH = "/judas/v2"
MAX_FRAME = 65536
MAX_PEERS = 8


async def to_tcp(ws, writer):
    while True:
        async with asyncio.timeout(12):
            frame = await ws.recv()
            if not isinstance(frame, bytes) or len(frame) <= 4 or int.from_bytes(
                    frame[:4], "big") != len(frame) - 4:
                await ws.close(1002, "expected one framed binary payload")
                return
            writer.write(frame)
            await writer.drain()


async def to_browser(ws, reader):
    while True:
        async with asyncio.timeout(12):
            header = await reader.readexactly(4)
            size = int.from_bytes(header, "big")
            if not 0 < size <= MAX_FRAME:
                await ws.close(1002, "invalid TCP frame length")
                return
            await ws.send(header + await reader.readexactly(size))


class Connection(ServerConnection):
    # The handshake can fail after TCP opens but before the handler runs.
    upstream = None

    def connection_lost(self, exc):
        if self.upstream:
            self.upstream[1].close()
        super().connection_lost(exc)


async def relay(ws):
    reader, writer = ws.upstream
    tasks = [asyncio.create_task(to_tcp(ws, writer)),
             asyncio.create_task(to_browser(ws, reader))]
    try:
        await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
    finally:
        for task in tasks:
            task.cancel()
        writer.close()
        for result in await asyncio.gather(*tasks, return_exceptions=True):
            if isinstance(result, asyncio.CancelledError | ConnectionClosed):
                continue
            if isinstance(result, asyncio.IncompleteReadError | OSError):
                await ws.close(1011, "loopback stream ended or timed out")
            elif isinstance(result, BaseException):
                raise result
        try:
            await asyncio.wait_for(writer.wait_closed(), 2)
        except OSError:
            writer.transport.abort()


def bridge(port, page_port, target):
    if not all(0 < p <= 65535 for p in (port, page_port, target)) or len(
            {port, page_port, target}) != 3:
        raise ValueError("choose three distinct nonzero ports")
    opening = 0

    async def connect_target(ws, request, response):
        # Validate the upgrade, including Origin, before touching TCP. Never
        # acknowledge a WebSocket connection to an unavailable native endpoint.
        nonlocal opening
        if response.status_code != HTTPStatus.SWITCHING_PROTOCOLS:
            return
        if len(ws.server.connections) + opening >= MAX_PEERS:
            return ws.respond(HTTPStatus.SERVICE_UNAVAILABLE, "loopback bridge full\n")
        opening += 1
        try:
            ws.upstream = await asyncio.wait_for(
                asyncio.open_connection(HOST, target, limit=MAX_FRAME), 2)
            if ws.transport.is_closing():
                ws.upstream[1].close()
                return ws.respond(HTTPStatus.BAD_GATEWAY, "client closed\n")
        except OSError:
            return ws.respond(HTTPStatus.BAD_GATEWAY, "loopback target unavailable\n")
        finally:
            opening -= 1

    def check_request(ws, request):
        if request.path != PATH or request.headers.get_all("Host") != [f"{HOST}:{port}"]:
            return ws.respond(HTTPStatus.FORBIDDEN, "wrong loopback endpoint\n")

    return serve(relay, HOST, port, create_connection=Connection,
                 origins=[f"http://{HOST}:{page_port}"],
                 process_request=check_request, process_response=connect_target,
                 compression=None,
                 max_size=MAX_FRAME + 4, max_queue=4, write_limit=MAX_FRAME,
                 open_timeout=3, close_timeout=1, backlog=MAX_PEERS)


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("port", "page-port", "target"):
        parser.add_argument("--" + key, required=True, type=int)
    args = parser.parse_args()
    async with bridge(args.port, args.page_port, args.target) as server:
        print(f"ws://{HOST}:{args.port}{PATH} -> {HOST}:{args.target}", flush=True)
        await server.serve_forever()


if __name__ == "__main__":
    asyncio.run(main())
