"""Prepare the pinned lwIP release for an offline simulator build."""
import argparse
from hashlib import sha256
from io import BytesIO
from pathlib import Path, PurePosixPath
import tarfile
from tempfile import TemporaryDirectory
from urllib.request import urlopen

TAG = "STABLE-2_2_1_RELEASE"
COMMIT = "77dcd25a72509eb83f72b033d219b1d40cd8eb95"
ARCHIVE_SHA256 = "ce0b7461c0ad9602c376f0bf07c5eb7253b48c7bf66f011c6bf3e2a96731c539"
ARCHIVE_DIR = f"lwip-{TAG}"
ARCHIVE_URL = f"https://codeload.github.com/lwip-tcpip/lwip/tar.gz/refs/tags/{TAG}"
MAX_ARCHIVE = 3_000_000


def archive_bytes(path):
    if path:
        with path.open("rb") as file:
            return file.read(MAX_ARCHIVE + 1)
    with urlopen(ARCHIVE_URL, timeout=15) as response:
        if response.url != ARCHIVE_URL:
            raise ValueError("Unerwartete Weiterleitung beim Laden von lwIP.")
        return response.read(MAX_ARCHIVE + 1)


def prepare(data, destination):
    if len(data) > MAX_ARCHIVE or sha256(data).hexdigest() != ARCHIVE_SHA256:
        raise ValueError("Die SHA-256-Prüfsumme der lwIP-Datei passt nicht.")
    if destination.exists():
        raise ValueError(f"{destination} existiert bereits. Quelle mit make test verwenden.")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="lwip-", dir=destination.parent) as temp:
        with tarfile.open(fileobj=BytesIO(data), mode="r:gz") as archive:
            members = archive.getmembers()
            if archive.pax_headers.get("comment") != COMMIT:
                raise ValueError("Das Archiv enthält einen unerwarteten Commit.")
            for member in members:
                path = PurePosixPath(member.name)
                if (not path.parts or path.parts[0] != ARCHIVE_DIR or
                        ".." in path.parts or not (member.isdir() or member.isfile())):
                    raise ValueError("Das lwIP-Archiv enthält einen ungültigen Pfad.")
            archive.extractall(temp, members=members, filter="data")
        source = Path(temp) / ARCHIVE_DIR
        if not (source / "COPYING").is_file() or not (source / "src/core/init.c").is_file():
            raise ValueError("Das lwIP-Archiv ist unvollständig.")
        source.rename(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, help="Local copy of the exact upstream archive")
    parser.add_argument("--destination", type=Path, default=Path("build/lwip"))
    args = parser.parse_args()
    try:
        prepare(archive_bytes(args.archive), args.destination)
    except (OSError, ValueError, tarfile.TarError) as error:
        raise SystemExit(str(error)) from None
    print(f"lwIP {TAG} ({COMMIT}) ready in {args.destination}")


if __name__ == "__main__":
    main()
