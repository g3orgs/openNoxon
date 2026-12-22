"""Build the H03 start page from the unchanged H02 web source."""
import argparse
from hashlib import sha256
from pathlib import Path

HERE = Path(__file__).resolve().parent
H02_SOURCE = HERE / "ui/index.html"
STATIONS = HERE.parents[1] / "uart-smoke/t09_stations.inc"
H02_ROOT_SHA256 = "bbbc46fa8b52ac9114587cd9e58c48b9610481f8b416901a7893be9ad9555f83"
TOKEN = b"{{LOCAL_TOKEN}}"
LAST_STATION = b"    <li><span>The Trip</span></li>\n"
SUNSHINE = b"    <li><span>Sunshine Live</span></li>\n"
SUNSHINE_RECORD = b'STATION("Sunshine Live", "http://stream.sunshine-live.de/live/mp3-192")'
ROOT_LIMIT = 13921


def build_root(source, stations):
    root = source.replace(TOKEN, b"")
    if source.count(TOKEN) != 1 or sha256(root).hexdigest() != H02_ROOT_SHA256:
        raise ValueError("Die H02-Vorlage entspricht nicht der archivierten Startseite.")
    if stations.splitlines().count(SUNSHINE_RECORD) != 1:
        raise ValueError("Sunshine Live fehlt in der Senderliste oder hat eine andere Stream-URL.")
    if root.count(LAST_STATION) != 1 or root.count(b"<title>openNoxon</title>") != 1:
        raise ValueError("Die Senderliste oder der Seitentitel der H02-Vorlage ist unklar.")

    root = root.replace(LAST_STATION, LAST_STATION + SUNSHINE)
    root = root.replace(b"<title>openNoxon</title>", b"<title>openNoxon H03</title>")
    if len(root) > ROOT_LIMIT:
        raise ValueError("Die H03-Startseite passt nicht in den Ressourcenumfang.")
    return root


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=HERE / "build/H03-root.html")
    output = parser.parse_args().output
    try:
        root = build_root(H02_SOURCE.read_bytes(), STATIONS.read_bytes())
        output.parent.mkdir(parents=True, exist_ok=True)
        if output.exists():
            if output.read_bytes() != root:
                raise ValueError("Die Ausgabedatei enthält anderen Inhalt.")
        else:
            with output.open("xb") as file:
                file.write(root)
    except (OSError, ValueError) as error:
        raise SystemExit(str(error)) from None
    print(f"{sha256(root).hexdigest()}  {output} ({len(root)} Byte)")


if __name__ == "__main__":
    main()
