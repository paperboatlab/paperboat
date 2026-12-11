#!/usr/bin/env python3
"""usage: scripts/check_runtime_signers.py [runtimes/<name>/runtime.toml ...] : each runtime that names an
image.signer has its pinned digest signed by that identity (cosign keyless), checked with `cosign verify`

The signature is checked here, once, in CI, when a digest is pinned (owner, pb#357). A user's machine never runs
cosign: the daemon pulls the image by its sha256 digest, which already fixes its content, and the signer stays in the
manifest for this check and for audit. Default: every runtimes/*/runtime.toml. A manifest without a signer is skipped;
one with a signer but no digest fails (the daemon's manifest parser refuses it too). Exits 1 if any doesn't verify.
"""

import subprocess
import sys
from pathlib import Path

if sys.version_info < (3, 11):  # tomllib; macOS's /usr/bin/python3 is 3.9 (#421)
    sys.exit(f"{Path(__file__).name}: needs Python 3.11 or newer, this is {sys.version.split()[0]}")
import tomllib  # noqa: E402

DEFAULT_ISSUER = "https://token.actions.githubusercontent.com"


def main(argv: list[str]) -> int:
    root = Path(__file__).resolve().parent.parent
    manifests = [Path(a) for a in argv] or sorted((root / "runtimes").glob("*/runtime.toml"))
    failed = checked = 0
    for path in manifests:
        m = tomllib.loads(path.read_text())
        if m.get("enabled", True) is False:
            continue
        image = m.get("image", {})
        signer = image.get("signer", "")
        if not signer:
            print(f"{path}: no signer: skipped")
            continue
        digest = image.get("digest", "")
        if not digest:
            print(f"::error file={path}::a signer without a pinned digest")
            failed += 1
            continue
        ref = image["ref"].rsplit(":", 1)[0] + "@" + digest  # by digest alone: what the daemon pulls
        issuer = image.get("issuer", DEFAULT_ISSUER)
        r = subprocess.run(["cosign", "verify", "--certificate-identity-regexp", signer, "--certificate-oidc-issuer", issuer, ref],
                           capture_output=True, text=True)
        checked += 1
        if r.returncode == 0:
            print(f"{path}: {ref} is signed by {signer}")
        else:
            why = (r.stderr or r.stdout).strip().splitlines()
            print(f"::error file={path}::{ref} is not signed by {signer}: {why[-1] if why else 'cosign verify failed'}")
            failed += 1
    print(f"{checked} signed runtime(s) checked, {failed} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
