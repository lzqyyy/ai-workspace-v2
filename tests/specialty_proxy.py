"""Forward two local ports to the two Core instances used by request_limits.py."""
import asyncio
import os


async def relay(reader, writer):
    try:
        while data := await reader.read(65536):
            writer.write(data)
            await writer.drain()
    except (ConnectionError, asyncio.CancelledError):
        pass
    finally:
        writer.close()


async def handle(client_reader, client_writer, target_host, target_port):
    try:
        target_reader, target_writer = await asyncio.open_connection(target_host, target_port)
    except OSError:
        client_writer.close()
        await client_writer.wait_closed()
        return
    await asyncio.gather(
        relay(client_reader, target_writer),
        relay(target_reader, client_writer),
    )


async def main():
    targets = (
        (int(os.environ["BASE_PORT"]), os.environ["BASE_TARGET"]),
        (int(os.environ["ALT_PORT"]), os.environ["ALT_TARGET"]),
    )
    servers = []
    for port, target in targets:
        host, raw_port = target.rsplit(":", 1)
        servers.append(await asyncio.start_server(
            lambda reader, writer, host=host, port=int(raw_port): handle(reader, writer, host, port),
            "0.0.0.0",
            port,
        ))
    await asyncio.Event().wait()


if __name__ == "__main__":
    asyncio.run(main())
