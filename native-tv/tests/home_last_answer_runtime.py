"""Home's first answer after a start: what the TV gave before it, at once, while the TV is still busy."""
import json
import os
from pathlib import Path
import signal
import stat
import subprocess
import sys
import tempfile
import time
from urllib.error import HTTPError, URLError
from urllib.request import Request, urlopen

from home_catalogue_runtime import get_json, unused_port_pair

TOKEN = "home-last-answer-token"
CATALOGUE = "/api/home/catalogue?view=1"
# Longer than any answer that does not wait for the TV, on a busy machine too.
SLOW_SECONDS = 1.5


class Server:
    """The daemon on `root`, with a TV that takes `slow` seconds for each answer, or gives none."""

    def __init__(self, binary, fake_luna, root, slow=0.0, silent=False):
        luna = root / "luna-send"
        luna.write_text("#!/bin/sh\n" + ("exit 1\n" if silent else
                        "case \" $* \" in *\" -i \"*) ;; *) sleep %s ;; esac\nexec '%s' \"$@\"\n" % (slow, fake_luna)))
        luna.chmod(luna.stat().st_mode | stat.S_IXUSR)
        self.port, _ = unused_port_pair()
        (root / "assets").mkdir(exist_ok=True)
        config = root / "config.json"
        config.write_text(json.dumps({"host": "127.0.0.1", "port": self.port, "token": TOKEN,
                                      "allowControl": True}))
        self.details = root / "luna-details.jsonl"
        self.details.write_text("")
        environment = dict(os.environ, TVWEB_LUNA_SEND=str(luna), TVWEB_DATA_DIR=str(root),
                           NATIVETV_FAKE_LUNA_MODE="home-catalogue",
                           NATIVETV_FAKE_LUNA_DETAILS=str(self.details))
        self.process = subprocess.Popen(
            [str(binary), "--config", str(config), "--heartbeat", str(root / "tvweb.beat"),
             "--workers", "8", "--listen", "--assets-root", str(root / "assets")],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=environment)

    def __enter__(self):
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline and self.process.poll() is None:
            try:
                if get_json(self.port, "/api/caps", TOKEN)[0] == 200:
                    return self
            except (OSError, URLError, ValueError):
                pass
            time.sleep(0.02)
        raise AssertionError("native daemon did not start")

    def __exit__(self, *_):
        self.process.send_signal(signal.SIGTERM)
        try:
            self.process.wait(timeout=8)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait(timeout=3)

    def catalogue(self):
        # get_json waits 5 s, less than a slow TV may take for a first answer.
        request = Request("http://127.0.0.1:%d%s" % (self.port, CATALOGUE),
                          headers={"Authorization": "Bearer " + TOKEN})
        with urlopen(request, timeout=40) as response:
            return json.loads(response.read().decode("utf-8"))

    def open_app(self, app):
        request = Request("http://127.0.0.1:%d/api/home/open" % self.port,
                          data=json.dumps({"kind": "app", "id": app}).encode(), method="POST",
                          headers={"Authorization": "Bearer " + TOKEN, "Content-Type": "application/json"})
        try:
            with urlopen(request, timeout=40) as response:
                return json.loads(response.read().decode("utf-8"))
        except HTTPError as error:
            return json.loads(error.read().decode("utf-8"))

    def asked(self, uri):
        return any(json.loads(line)["uri"] == uri for line in self.details.read_text().splitlines())


def ids(items):
    return [item["id"] for item in items]


def wait_for(condition, what, seconds=30):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if condition():
            return
        time.sleep(0.1)
    raise AssertionError(what)


def main():
    binary, fake_luna = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    with tempfile.TemporaryDirectory(prefix="nativetv-home-last-") as folder:
        root = Path(folder)
        (root / "home.json").write_text(json.dumps({"enabled": True, "showLive": False}))
        kept = root / "home-last.json"

        with Server(binary, fake_luna, root) as server:
            first = server.catalogue()
            assert len(first["apps"]) == 3 and len(first["devices"]) == 3
            wait_for(kept.exists, "the TV's answer was not kept")
        assert ids(json.loads(kept.read_text())["apps"]) == ids(first["apps"])

        # Kept from before an app went and another came.
        old = json.loads(kept.read_text())
        gone = dict(old["apps"][0], id="com.example.gone", title="Gone")
        missing = old["apps"][1]["id"]
        old["apps"] = [old["apps"][0], gone]
        kept.write_text(json.dumps(old))

        with Server(binary, fake_luna, root, slow=SLOW_SECONDS) as server:
            began = time.monotonic()
            at_once = server.catalogue()
            took = time.monotonic() - began
            assert took < SLOW_SECONDS, "the first answer waited %.1f s for the TV" % took
            assert ids(at_once["apps"]) == ids(old["apps"]) and ids(at_once["devices"]) == ids(first["devices"])
            # An app the kept list does not have is looked for on the TV, not refused.
            assert server.open_app(missing)["ok"] is True, "a new app could not be opened after a start"
            assert server.asked("com.webos.applicationManager/launch")
            wait_for(lambda: ids(server.catalogue()["apps"]) == ids(first["apps"]),
                     "the TV's own answer did not replace the kept one")
        assert ids(json.loads(kept.read_text())["apps"]) == ids(first["apps"])

        # Nothing changed, so nothing is written: the TV's storage wears with each write.
        before = kept.stat().st_mtime_ns
        with Server(binary, fake_luna, root) as server:
            server.catalogue()
            wait_for(lambda: server.asked("com.webos.service.eim/getAllInputStatus"), "the inputs were not read")
            time.sleep(0.5)
            server.catalogue()
        assert kept.stat().st_mtime_ns == before, "an unchanged answer was written again"

        # A TV that answers nothing leaves Home as it was.
        with Server(binary, fake_luna, root, silent=True) as server:
            for _ in range(3):
                silent = server.catalogue()
                assert ids(silent["apps"]) == ids(first["apps"]) and silent["sources"]["apps"] is True
                time.sleep(0.4)
    print("Home's last answer: 4 starts passed")


if __name__ == "__main__":
    main()
