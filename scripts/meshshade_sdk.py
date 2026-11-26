# SPDX-License-Identifier: GPL-3.0-or-later
"""Synchronous Python client for one MeshShade document."""

import json
import subprocess
import urllib.error
import urllib.request


class MeshShadeError(RuntimeError):
    def __init__(self, code, message):
        self.code = code
        super().__init__(message)


class Client:
    def __init__(self, executable=None, *, port=None, token=None):
        if (executable is None) == (port is None):
            raise ValueError("Provide a CLI executable or a desktop port")
        if port is not None and (not isinstance(port, int) or not 1 <= port <= 65535 or not token):
            raise ValueError("Provide a valid desktop port and token")
        self.port, self.token = port, token
        self.process = None
        if executable is not None:
            self.process = subprocess.Popen(
                [executable, "jsonl"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                text=True, encoding="utf-8",
            )
        self.closed = False

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def close(self):
        if self.closed:
            return
        self.closed = True
        if self.process is not None:
            self.process.stdin.close()
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.terminate()
                try:
                    self.process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    self.process.kill()
                    self.process.wait()
            finally:
                self.process.stdout.close()

    def _request(self, request):
        if self.closed:
            raise MeshShadeError("Closed", "The MeshShade client is closed")
        body = json.dumps(request, ensure_ascii=True, allow_nan=False)
        if self.process is not None:
            try:
                self.process.stdin.write(body + "\n")
                self.process.stdin.flush()
                payload = self.process.stdout.readline()
            except BrokenPipeError as error:
                raise MeshShadeError("ConnectionClosed", "MeshShade CLI stopped") from error
            if not payload:
                raise MeshShadeError("ConnectionClosed", "MeshShade CLI stopped")
            response = json.loads(payload)
        else:
            req = urllib.request.Request(
                f"http://127.0.0.1:{self.port}/v1", data=body.encode("utf-8"),
                headers={"Content-Type": "application/json", "Authorization": f"Bearer {self.token}"},
            )
            # The document lives on the same machine, independent of ambient HTTP proxies.
            opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
            try:
                with opener.open(req, timeout=150) as stream:
                    response = json.load(stream)
            except urllib.error.HTTPError as error:
                try:
                    response = json.loads(error.read())
                except (ValueError, UnicodeError):
                    raise MeshShadeError(str(error.code), error.reason) from error
                if not isinstance(response, dict) or "error" not in response:
                    raise MeshShadeError(str(error.code), error.reason) from error
        if "error" in response:
            error = response["error"]
            raise MeshShadeError(error["code"], error["message"])
        return response

    def describe(self):
        return self._request({"method": "describe"})["operations"]

    def invoke(self, name, /, **arguments):
        return self._request({"method": "invoke", "name": name, "arguments": arguments})
