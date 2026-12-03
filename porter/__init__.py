from dataclasses import dataclass
from fnmatch import fnmatchcase
from pathlib import Path

IMAGE_ABI_VERSION = 2
RUNTIME_INTERFACE_VERSION = 4
SHADER_PACK_VERSION = 2
ADAPTER_INTERFACE_VERSION = 2


def versions():
    return dict(image=IMAGE_ABI_VERSION, runtime=RUNTIME_INTERFACE_VERSION,
                shaders=SHADER_PACK_VERSION, adapter=ADAPTER_INTERFACE_VERSION)


@dataclass(frozen=True)
class BundleIdentity:
    prefix: str
    directory: str
    executable: str
    identifier: str
    version: str
    build: str
    display_name: str
    binary_sha256: str


@dataclass(frozen=True)
class ImagePatchResult:
    image: str
    files: tuple[str, ...] = ()


@dataclass(frozen=True)
class DirectoryOverlay:
    directory: Path
    date_time: tuple[int, int, int, int, int, int] | None = None
    exclude_patterns: tuple[str, ...] = ()

    def iter_files(self):
        """Yield files except matching relative paths; * also matches subdirectories."""
        patterns = tuple(pattern.casefold() for pattern in self.exclude_patterns)
        for path in sorted(self.directory.rglob("*")):
            if path.is_file():
                relative = path.relative_to(self.directory).as_posix().casefold()
                if not any(fnmatchcase(relative, pattern) for pattern in patterns):
                    yield path
