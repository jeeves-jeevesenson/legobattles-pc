"""Fail loudly on changed or ambiguous release hooks."""

from hashlib import sha256
from pathlib import Path
from typing import Optional


class Source:
    """Check a known pre-hooked release and stage all replacements in memory."""

    def __init__(self, path: Path, expected: Optional[str] = None):
        self.path = path
        self.text = path.read_text(encoding="utf-8")
        digest = sha256(self.text.encode("utf-8")).hexdigest()
        if expected is not None and digest != expected:
            raise ValueError(f"Unsupported {path} (LF-normalized SHA-256 {digest})")

    def check(self, anchor: str, count: int = 1) -> None:
        found = self.text.count(anchor)
        if found != count:
            raise ValueError(
                f"{self.path}: expected {count} occurrence(s) of {anchor!r}, found {found}"
            )

    def replace(self, old: str, new: str, count: int = 1) -> None:
        self.check(old, count)
        self.text = self.text.replace(old, new)

    def write(self) -> None:
        self.path.write_text(self.text, encoding="utf-8")
