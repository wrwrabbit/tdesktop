import re
from pathlib import Path


def main():
    manifest = Path("Cargo.toml")
    old = b'serde = { version = "=1.0.229", features = ["derive"] }'
    new = b'serde = { version = "=1.0.230", features = ["derive"] }'
    contents, count = re.subn(
        rb"(?m)^" + re.escape(old) + rb"(?=\r?$)", new, manifest.read_bytes()
    )
    if count != 1:
        raise SystemExit("Expected one exact Serde 1.0.229 pin in Wallet Engine Cargo.toml")
    manifest.write_bytes(contents)


if __name__ == "__main__":
    main()
