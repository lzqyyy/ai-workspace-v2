"""Run deployment plugins on bounded snapshots over a private Unix socket."""

import contextlib
import hashlib
import json
import os
from pathlib import Path
import re
import resource
import signal
import socketserver
import struct
import subprocess
import sys
import tempfile


SOCKET = Path("/run/room-plugin-ipc/runner.sock")
MAX_REQUEST = 128 * 1024
MAX_RESPONSE = 16 * 1024
MAX_SOURCE = 64 * 1024
ERROR = b'{"error":"plugin execution failed"}'


def invoke(plugin_id, fingerprint):
    resource.setrlimit(resource.RLIMIT_FSIZE, (MAX_RESPONSE, MAX_RESPONSE))
    resource.setrlimit(resource.RLIMIT_CPU, (1, 1))
    if not re.fullmatch(r"[a-z][a-z0-9-]{0,63}", plugin_id):
        raise ValueError("invalid plugin ID")
    directory = Path("/plugins") / plugin_id
    path = directory / "plugin.py"
    if directory.is_symlink() or path.is_symlink() or not path.is_file():
        raise ValueError("plugin source is unavailable")
    with path.open("rb") as stream:
        code = stream.read(MAX_SOURCE + 1)
    if len(code) > MAX_SOURCE or hashlib.sha256(code).hexdigest() != fingerprint:
        raise ValueError("plugin source does not match its deployment manifest")
    snapshot = json.load(sys.stdin)
    plugin = {"__name__": "workspace_deployed_plugin"}
    with contextlib.redirect_stdout(sys.stderr):
        exec(compile(code, str(path), "exec"), plugin)
        result = plugin["handle"](snapshot)
    if not isinstance(result, dict):
        raise ValueError("plugin must return an object")
    sys.stdout.write(json.dumps({"result": result}, ensure_ascii=False, allow_nan=False, separators=(",", ":")))


def run(request):
    if not isinstance(request, dict) or set(request) != {"id", "source_sha256", "snapshot"}:
        return ERROR
    plugin_id, fingerprint = request["id"], request["source_sha256"]
    if not isinstance(plugin_id, str) or not isinstance(fingerprint, str) or not re.fullmatch(r"[a-f0-9]{64}", fingerprint):
        return ERROR
    if not isinstance(request["snapshot"], dict):
        return ERROR
    payload = json.dumps(request["snapshot"], ensure_ascii=False, separators=(",", ":")).encode()
    with tempfile.TemporaryFile() as output, subprocess.Popen(
        [sys.executable, "-I", "-B", __file__, "--invoke", plugin_id, fingerprint],
        stdin=subprocess.PIPE,
        stdout=output,
        stderr=subprocess.DEVNULL,
        cwd="/tmp",
        env={},
        start_new_session=True,
    ) as process:
        try:
            process.communicate(payload, timeout=1)
        except subprocess.TimeoutExpired:
            return ERROR
        finally:
            with contextlib.suppress(ProcessLookupError):
                os.killpg(process.pid, signal.SIGKILL)
        if process.returncode != 0:
            return ERROR
        output.seek(0)
        return output.read(MAX_RESPONSE) or ERROR


class Request(socketserver.StreamRequestHandler):
    timeout = 1

    def handle(self):
        try:
            (length,) = struct.unpack("!I", self.rfile.read(4))
            if not 0 < length <= MAX_REQUEST:
                return
            payload = self.rfile.read(length)
            response = run(json.loads(payload)) if len(payload) == length else ERROR
            self.wfile.write(struct.pack("!I", len(response)) + response)
        except (OSError, ValueError, RecursionError, struct.error):
            return


if __name__ == "__main__":
    if len(sys.argv) == 4 and sys.argv[1] == "--invoke":
        invoke(sys.argv[2], sys.argv[3])
    else:
        SOCKET.unlink(missing_ok=True)
        os.umask(0o077)
        with socketserver.UnixStreamServer(str(SOCKET), Request) as server:
            server.serve_forever()
