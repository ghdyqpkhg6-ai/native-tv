"""Photographs sent from Aurelle: the gallery's routes, what they refuse, and what they leave alone."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time
from urllib.error import URLError

from home_wallpapers_runtime import request, unused_port_pair

TOKEN = "home-gallery-runtime-token"
FIXTURE = (Path(__file__).resolve().parent / "fixtures/tv/home-wallpaper.jpg").read_bytes()


def segments(jpeg):
    at = 2
    while jpeg[at + 1] != 0xda:
        length = struct.unpack(">H", jpeg[at + 2:at + 4])[0]
        yield at, jpeg[at + 1], length
        at += 2 + length


def picture(width, height, mark=b"", metadata=b""):
    """The fixture with another size in its frame header, no metadata, and `mark` so that two differ."""
    kept = b""
    for at, marker, length in segments(FIXTURE):
        part = bytearray(FIXTURE[at:at + 2 + length])
        if marker in (0xc0, 0xc2):
            part[5:9] = struct.pack(">HH", height, width)
        if marker not in (0xe1, 0xed, 0xfe):
            kept += bytes(part)
        end = at + 2 + length
    extra = b""
    if mark:
        extra += b"\xff\xec" + struct.pack(">H", 2 + len(mark)) + mark
    if metadata:
        extra += metadata[:2] + struct.pack(">H", len(metadata)) + metadata[2:]
    return b"\xff\xd8" + extra + kept + FIXTURE[end:]


def photo(name):
    mark = name.encode()
    parts = {"fill": picture(1920, 1080, mark), "fit": picture(1440, 1080, mark),
             "blur": picture(480, 270, mark), "thumb": picture(352, 198, mark)}
    return "a" + hashlib.sha256(parts["fill"]).hexdigest()[:8], parts


class Tv:
    def __init__(self, binary, fake_luna, root, **config):
        self.port, _ = unused_port_pair()
        (root / "assets").mkdir(exist_ok=True)
        path = root / "config.json"
        path.write_text(json.dumps(dict({"host": "127.0.0.1", "port": self.port, "token": TOKEN,
                                         "allowControl": True}, **config)))
        environment = dict(os.environ, TVWEB_LUNA_SEND=str(fake_luna), TVWEB_DATA_DIR=str(root))
        self.process = subprocess.Popen(
            [str(binary), "--config", str(path), "--heartbeat", str(root / "tvweb.beat"), "--workers", "8",
             "--listen", "--assets-root", str(root / "assets")],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, env=environment)

    def __enter__(self):
        deadline = time.monotonic() + 30
        while time.monotonic() < deadline and self.process.poll() is None:
            try:
                if request(self.port, "/api/caps", TOKEN)[0] == 200:
                    return self
            except (OSError, URLError):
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

    def read(self, path):
        status, _, body = request(self.port, path, TOKEN)
        assert status == 200, (path, status, body[:200])
        return json.loads(body)

    def upload(self, photo_id, part, data, headers=None):
        status, _, body = request(self.port, "/api/home/gallery/upload?id=%s&part=%s" % (photo_id, part), TOKEN,
                                  dict({"Content-Type": "image/jpeg"}, **(headers or {})), "POST", data)
        return status, json.loads(body)

    def change(self, body, headers=None):
        status, _, answer = request(self.port, "/api/home/gallery", TOKEN,
                                    dict({"Content-Type": "application/json"}, **(headers or {})), "POST",
                                    json.dumps(body).encode())
        return status, json.loads(answer)

    def send(self, name, title, tone="day"):
        photo_id, parts = photo(name)
        for part, data in parts.items():
            assert self.upload(photo_id, part, data) == (200, {"ok": True}), part
        status, answer = self.change({"action": "add", "id": photo_id, "name": title,
                                      "orientation": "landscape", "tone": tone})
        assert status == 200, answer
        return photo_id, parts, answer


def refused(answer, status, code):
    assert answer[0] == status and answer[1]["ok"] is False and answer[1].get("code") == code, answer


def main():
    binary, fake_luna = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    with tempfile.TemporaryDirectory(prefix="nativetv-home-gallery-") as folder:
        root = Path(folder)
        (root / "home.json").write_text(json.dumps({"enabled": True, "showLive": False}))
        uploads = root / "home-wallpaper-uploads"
        sent, copied = uploads / "aurelle", uploads / "gallery"

        def copy_gallery():  # as fork-tools/sync-wallpapers.ps1 does: the folder is swapped whole
            shutil.rmtree(copied, ignore_errors=True)
            copied.mkdir(parents=True)
            for part in ("", "-fit", "-blur", "-thumb"):
                (copied / ("g01%s.jpg" % part)).write_bytes(picture(320, 180))
            (copied / "gallery.json").write_text(json.dumps({"revision": "0123456789ab", "items": [
                {"id": "g01", "name": "Lake", "orientation": "landscape", "fitW": 1920, "fitH": 1080, "tone": "day"}]}))

        with Tv(binary, fake_luna, root) as tv:
            empty = tv.read("/api/home/gallery")
            assert empty["items"] == [] and empty["max"] == 200 and empty["freeBytes"] > 0
            assert not sent.exists(), "reading the gallery made a folder"

            copy_gallery()
            before = tv.read("/api/home/gallery")
            assert [(i["id"], i["source"]) for i in before["items"]] == [("g01", "")]

            # A photograph, from its four pictures to the wallpaper.
            first, parts, answer = tv.send("one", "12 July 2026\n")
            assert [(i["id"], i["source"]) for i in answer["items"]] == [("g01", ""), (first, "aurelle")]
            assert answer["items"][1]["name"] == "12 July 2026", "a control character stayed in the name"
            assert answer["items"][1]["bytes"] == sum(map(len, parts.values()))
            assert answer["revision"] != before["revision"]
            catalogue = tv.read("/api/home/catalogue?view=1")["wallpapers"]["gallery"]
            assert catalogue[1]["id"] == first and catalogue[1]["fitW"] == 1440 and catalogue[1]["tone"] == "day"
            for part, data in parts.items():
                slot = first + ("" if part == "fill" else "-" + part)
                status, _, body = request(tv.port, "/api/home/wallpaper?slot=" + slot, TOKEN)
                assert status == 200 and body == data, slot
            status, _, body = request(tv.port, "/api/home/layout", TOKEN, {"Content-Type": "application/json"}, "POST",
                                      json.dumps({"wallpaper": first}).encode())
            assert status == 200 and tv.read("/api/home/catalogue?view=1")["layout"]["wallpaper"] == first, body[:200]

            # Sent twice, it is one; sent later, it stands before the others.
            assert len(tv.send("one", "12 July 2026")[2]["items"]) == 2
            second, _, answer = tv.send("two", "")
            assert [i["id"] for i in answer["items"]] == ["g01", second, first]
            assert all(oct(path.stat().st_mode & 0o777) == "0o600" for path in sent.iterdir())
            assert not list(sent.glob("*.part"))

            # What is refused, and that nothing is left of it.
            other, pictures = photo("three")
            files = sorted(path.name for path in sent.iterdir())
            for exif in (b"\xff\xe1Exif\0\0where it was taken", b"\xff\xfea comment", b"\xff\xedPhotoshop 3.0\0"):
                refused(tv.upload(other, "fit", picture(1440, 1080, b"", exif)), 400, "metadata")
            refused(tv.upload(other, "fill", picture(1280, 720)), 400, "picture")
            refused(tv.upload(other, "thumb", picture(1920, 1080)), 400, "picture")
            refused(tv.upload(other, "fit", b"\xff\xd8 not a picture \xff\xd9"), 400, "picture")
            refused(tv.upload("a00000000", "fill", pictures["fill"]), 400, "request")
            for bad in ("g01", "a1234567", "A12345678", "../../etc", "a1234567g", "afternoon"):
                refused(tv.upload(bad, "fit", pictures["fit"]), 400, "request")
            refused(tv.upload(other, "cover", pictures["fit"]), 400, "request")
            assert sorted(path.name for path in sent.iterdir()) == files
            assert tv.upload(other, "fill", pictures["fill"], {"Content-Type": "image/png"})[0] == 415
            assert tv.upload(other, "fill", pictures["fill"], {"Origin": "http://elsewhere.example"})[0] == 403
            assert tv.change({"action": "remove", "ids": [first]}, {"Origin": "http://elsewhere.example"})[0] == 403
            refused(tv.change({"action": "add", "id": other, "orientation": "landscape"}), 409, "incomplete")
            refused(tv.change({"action": "add", "id": first, "orientation": "round"}), 400, "request")
            refused(tv.change({"action": "empty"}), 400, "request")

            # Removing: only what came from Aurelle, and all or nothing.
            refused(tv.change({"action": "remove", "ids": [first, "g01"]}), 400, "request")
            refused(tv.change({"action": "remove", "ids": []}), 400, "request")
            assert len(tv.read("/api/home/gallery")["items"]) == 3 and (copied / "g01.jpg").exists()
            status, answer = tv.change({"action": "remove", "ids": [first]})
            assert status == 200 and [i["id"] for i in answer["items"]] == ["g01", second]
            assert not list(sent.glob(first + "*")) and (copied / "g01.jpg").exists()

            # The gallery copied again over SSH does not take the photographs with it.
            copy_gallery()
            assert [i["id"] for i in tv.read("/api/home/gallery")["items"]] == ["g01", second]

            # Another edit of a photograph takes its place, behind the apps too.
            def replace(name, old):
                photo_id, parts = photo(name)
                for part, data in parts.items():
                    assert tv.upload(photo_id, part, data)[0] == 200
                return photo_id, tv.change({"action": "add", "id": photo_id, "name": "", "orientation": "landscape",
                                            "replaces": old})

            def behind():
                return tv.read("/api/home/catalogue?view=1")["layout"]["wallpaper"]

            assert request(tv.port, "/api/home/layout", TOKEN, {"Content-Type": "application/json"}, "POST",
                           json.dumps({"wallpaper": second}).encode())[0] == 200
            edited, (status, answer) = replace("two, warmer", second)
            assert status == 200 and [i["id"] for i in answer["items"]] == ["g01", edited], answer
            assert behind() == edited and not list(sent.glob(second + "*"))
            same, (status, answer) = replace("two, warmer", edited)
            assert status == 200 and same == edited and len(answer["items"]) == 2 and behind() == edited
            new, (status, answer) = replace("five", second)  # one that is gone: simply a new photograph
            assert status == 200 and [i["id"] for i in answer["items"]] == ["g01", new, edited] and behind() == edited
            for bad in ("g01", "", "../index", 7):
                refused(replace("six", bad)[1], 400, "request")

            # A full gallery takes another edit, and nothing else.
            index = json.loads((sent / "index.json").read_text())
            many = dict(index, items=index["items"] + [dict(index["items"][0], id="a%08x" % n) for n in range(198)])
            shutil.rmtree(copied)
            (sent / "index.json").write_text(json.dumps(many))
            refused(replace("six", "a99999999")[1], 409, "full")
            six, (status, answer) = replace("six", new)
            assert status == 200 and len(answer["items"]) == 200 and answer["items"][0]["id"] == six
            assert answer["items"][-1]["id"] == "a%08x" % 197, "the oldest fell off the end"
            (sent / "index.json").write_text(json.dumps(dict(index, items=[i for i in index["items"] if i["id"] == edited])))
            copy_gallery()
            second = edited

            # A damaged index, or none: the copy stands in, and the next change writes both anew.
            extra, _, answer = tv.send("seven", "Seven")
            kept, whole = [i["id"] for i in answer["items"]], (sent / "index.json").read_text()
            assert (sent / "index-copy.json").read_text() == whole
            revision = tv.read("/api/home/gallery")["revision"]
            for damaged in (whole[:len(whole) // 2], "", "[]", "{}", '{"items": 7}', "\0" * 300, None):
                (sent / "index.json").unlink()
                if damaged is not None:
                    (sent / "index.json").write_text(damaged)
                answer = tv.read("/api/home/gallery")
                assert [i["id"] for i in answer["items"]] == kept and answer["revision"] == revision, (damaged, answer)
            for name in sent.glob("a*.jpg"):  # old enough to be cleared away, were they not in the copy
                os.utime(name, (time.time() - 7200,) * 2)
            photo_id, pieces = photo("eight")
            assert tv.upload(photo_id, "thumb", pieces["thumb"])[0] == 200
            assert all(len(list(sent.glob(i + "*.jpg"))) == 4 for i in kept if i[0] == "a")
            # The copy is one change older: what it names without its pictures is not shown.
            older = (sent / "index-copy.json").read_text()
            status, answer = tv.change({"action": "remove", "ids": [extra]})
            assert status == 200 and [i["id"] for i in answer["items"]] == [i for i in kept if i != extra], answer
            assert json.loads((sent / "index.json").read_text())["items"], "written anew"
            (sent / "index-copy.json").write_text(older)
            (sent / "index.json").write_text("{")
            assert [i["id"] for i in tv.read("/api/home/gallery")["items"]] == [i for i in kept if i != extra]
            (sent / "index.json").write_text(json.dumps(dict(index, items=[i for i in index["items"] if i["id"] == edited])))

            # An upload given up is cleared away with the next one, a running one is not.
            assert tv.upload(other, "fill", pictures["fill"])[0] == 200
            os.utime(sent / (other + ".jpg"), (time.time() - 7200,) * 2)
            last, _ = photo("four")
            assert tv.upload(last, "fit", pictures["fit"])[0] == 200
            assert not (sent / (other + ".jpg")).exists() and (sent / (last + "-fit.jpg")).exists()

            # What the screen saver shows.
            def saver():
                status, _, body = request(tv.port, "/api/home/beat", TOKEN, {"Content-Type": "application/json"},
                                          "POST", b"{}")
                assert status == 200
                return json.loads(body)["saverSource"]

            assert saver() == "clock", "the live wallpapers are off"

            # Its settings: a time and what it shows are saved together, the seconds alone.
            def save(body):
                status, _, answer = request(tv.port, "/api/screentime", TOKEN, {"Content-Type": "application/json"},
                                            "POST", json.dumps(body).encode())
                return status, answer

            shown = lambda: tv.read("/api/home/catalogue?view=1")["saver"]
            assert shown() == {"source": "clock", "minutes": 0, "seconds": 20}
            assert save({"saverMinutes": 5, "saverSource": "aurelle"})[0] == 200
            assert save({"saverSeconds": 30})[0] == 200
            assert shown() == {"source": "aurelle", "minutes": 5, "seconds": 30} and saver() == "aurelle"
            photos = tv.read("/api/screensaver")["photos"]
            assert photos["sources"] == [{"id": "aurelle", "count": 1}, {"id": "gallery", "count": 2}], photos
            assert photos["writable"] is True and photos["minutes"] == 5 and photos["source"] == "aurelle"
            assert photos["seconds"] in photos["secondChoices"] and photos["minutes"] in photos["choices"]
            for bad in ({"saverSeconds": 4}, {"saverSeconds": 601}, {"saverSeconds": 20.5}, {"saverSource": "clock"}):
                assert save(bad)[0] == 400, bad
            assert shown() == {"source": "aurelle", "minutes": 5, "seconds": 30}

        for source, expected in (("aurelle", "aurelle"), ("gallery", "gallery")):
            with Tv(binary, fake_luna, root, screenTime={"saverMinutes": 5, "saverSource": source}) as tv:
                status, _, body = request(tv.port, "/api/home/beat", TOKEN, {"Content-Type": "application/json"},
                                          "POST", b"{}")
                beat = json.loads(body)
                assert beat["saverSource"] == expected and beat["saverOn"] is True, beat
                if source == "aurelle":
                    assert tv.change({"action": "remove", "ids": [second]})[0] == 200
                    beat = json.loads(request(tv.port, "/api/home/beat", TOKEN,
                                              {"Content-Type": "application/json"}, "POST", b"{}")[2])
                    assert beat["saverSource"] == "gallery", "without photographs the gallery stands in"

        # Read only: the TV's owner switched controls off. The TV itself is still trusted with them.
        with Tv(binary, fake_luna, root, allowControl=False) as tv:
            assert tv.read("/api/home/gallery")["ok"] is True
    print("Aurelle's photographs: routes, refusals, removal, copy and screen saver passed")


if __name__ == "__main__":
    main()
