"""Run the two NetworkBrowserLoopback builds in real headless Chromium."""
import argparse
import asyncio
import contextlib
from functools import partial
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import logging
from pathlib import Path
import socket
import sys
import threading

from playwright.async_api import async_playwright
from websockets.asyncio.client import connect
from websockets.asyncio.server import serve
from websockets.exceptions import InvalidStatus

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from browser_loopback import HOST, MAX_PEERS, PATH, bridge


class Page(SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cross-Origin-Opener-Policy", "same-origin")
        self.send_header("Cross-Origin-Embedder-Policy", "require-corp")
        super().end_headers()

    def log_message(self, *args):
        pass


@contextlib.contextmanager
def serve_page(www):
    with ThreadingHTTPServer((HOST, 0), partial(Page, directory=www)) as http:
        thread = threading.Thread(target=http.serve_forever)
        thread.start()
        try:
            yield http.server_port
        finally:
            http.shutdown()
            thread.join()


async def run(browser, page_port, port, query, expected):
    page = await browser.new_page()
    result = asyncio.get_running_loop().create_future()

    def message(msg):
        if msg.text.startswith(("PASS ", "FAIL ")):
            print(msg.text, flush=True)
            if not result.done() and (msg.text.startswith("FAIL ") or msg.text == expected):
                result.set_result(msg.text)

    page.on("console", message)
    page.on("pageerror", lambda e: print("page error", e))
    await page.goto(f"http://{HOST}:{page_port}/?port={port}{query}")
    await page.get_by_role("button", name="Play", exact=True).click(timeout=10000)
    value = await asyncio.wait_for(result, 15)
    assert value == expected, value
    return page


async def probe(page, port, path, kind, expected):
    code = await asyncio.wait_for(page.evaluate("""([url, kind]) => new Promise(resolve => {
        const socket = new WebSocket(url);
        socket.onclose = e => resolve(e.code);
        socket.onopen = () => {
            if (kind === "deny" || kind === "offline") { resolve(0); socket.close(); return; }
            if (kind === "text") socket.send("text");
            if (kind === "bad") socket.send(new Uint8Array([0,0,0,2,65]));
            if (kind === "large") socket.send(new Uint8Array(65541));
        };
    })""", [f"ws://{HOST}:{port}{path}", kind]), 5)
    assert code == expected, (kind, code, expected)
    print("PASS", kind, path, code)


async def bad_server(browser, page_port, data):
    async def invalid(ws):
        await ws.send(data)
        await ws.wait_closed()

    async with serve(invalid, HOST, 0, origins=[f"http://{HOST}:{page_port}"],
                     compression=None, close_timeout=1) as server:
        port = server.sockets[0].getsockname()[1]
        page = await run(browser, page_port, port, f"&judasLoopback={port}&badServer",
                         "PASS inbound rejected")
        await page.close()


async def admission(port, page_port):
    url = f"ws://{HOST}:{port}{PATH}"
    origin = f"http://{HOST}:{page_port}"

    async def denied(value, expected):
        try:
            async with connect(url, origin=value, proxy=None):
                raise AssertionError("unexpected upgrade")
        except InvalidStatus as error:
            assert error.response.status_code == expected, error

    await denied(None, 403)
    await denied("null", 403)
    async with contextlib.AsyncExitStack() as stack:
        for _ in range(MAX_PEERS):
            await stack.enter_async_context(connect(url, origin=origin, proxy=None))
        await denied(origin, 503)
    print("PASS missing/null Origin denied and ninth peer refused")


async def test(args, host, page_port, other_port):
    target = int(await asyncio.wait_for(host.stdout.readline(), 5))
    with socket.socket() as sock:
        sock.bind((HOST, 0))
        port = sock.getsockname()[1]
    async with bridge(port, page_port, target), async_playwright() as pw:
        await admission(port, page_port)
        browser = await pw.chromium.launch(executable_path=args.chromium)
        print("Chromium", browser.version)
        denied = await run(browser, other_port, port, "&deny", "PASS join disabled")
        await probe(denied, port, PATH, "deny", 1006)
        page = await run(browser, page_port, port, "&deny&judasLoopback=0", "PASS join disabled")
        await probe(page, port, "/wrong", "deny", 1006)
        await page.close()
        page = await run(browser, page_port, port,
                         f"&deny&judasLoopback={port}&judasLoopback={port}",
                         "PASS join disabled")
        for kind, expected in (("text", 1002), ("bad", 1002), ("large", 1009)):
            await probe(page, port, PATH, kind, expected)
        await page.close()
        client = await run(browser, page_port, port, f"&judasLoopback={port}",
                           "PASS browser reconnect")
        code = await asyncio.wait_for(host.wait(), 5)
        assert code == 0, code
        print((await host.stdout.read()).decode().strip())
        await probe(client, port, PATH, "offline", 1006)
        await client.close()
        await bad_server(browser, page_port, b"\0\0\0\x02x")
        await bad_server(browser, page_port, (65537).to_bytes(4, "big") + bytes(65537))
        await browser.close()


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("host", type=Path)
    parser.add_argument("www", type=Path)
    parser.add_argument("--chromium")
    args = parser.parse_args()
    with serve_page(args.www) as page_port, serve_page(args.www) as other_port:
        host = await asyncio.create_subprocess_exec(
            args.host.resolve(), stdout=asyncio.subprocess.PIPE)
        try:
            await test(args, host, page_port, other_port)
        finally:
            if host.returncode is None:
                host.terminate()
                await host.wait()


if __name__ == "__main__":
    # Suppress only the expected handshake refusal tracebacks.
    logging.getLogger("websockets.server").addFilter(
        lambda record: record.getMessage() != "opening handshake failed")
    asyncio.run(main())
