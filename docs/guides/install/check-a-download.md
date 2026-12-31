# Check a download

Before you install a downloaded file you can find out two things: that it arrived whole, and that Paperboat's own release workflow built it. The packages carry no signature of their own, so your package manager can't check this for you.

You don't need this page for updates. `paperboat update --install` and the Launcher compare every file with its checksum before they install it.

## Compare the checksums

A checksum is a number worked out from every byte of a file. Each [release](https://github.com/paperboatlab/paperboat/releases) has a file `SHA256SUMS` with the checksums of all its files. Download it into the folder of the packages, then type there:

```sh
sha256sum -c SHA256SUMS --ignore-missing
```

The list names each Linux package twice, with its version and without, such as `paperboat-cli.rpm`. Each file that is there and whole gets a line:

```text
paperboat-cli_0.18.0-1_amd64.deb: OK
paperboat-devel_0.18.0-1_amd64.deb: OK
paperboat-launcher_0.18.0-1_amd64.deb: OK
```

On a Mac the command is `shasum -a 256 -c SHA256SUMS --ignore-missing`. A line that ends in `FAILED` means that the file isn't the one of the release. Download it again.

## Check who built it

A checksum from the same page as the file doesn't tell you who made the two. For that, GitHub keeps a signed record of each file: which workflow built it, and from which commit. The [GitHub CLI](https://cli.github.com/) compares a file with its record. Sign in once with `gh auth login`, then type, for each of your files, with the name that it has:

```sh
gh attestation verify paperboat-cli_*_amd64.deb --repo paperboatlab/paperboat \
  --signer-workflow paperboatlab/paperboat/.github/workflows/package.yml
```

The end of its answer names the workflow and the release:

```text
✓ Verification succeeded!

The following 1 attestation matched the policy criteria

- Attestation #1
  - Build repo:..... paperboatlab/paperboat
  - Build workflow:. .github/workflows/package.yml@refs/tags/v0.18.0
  - Signer repo:.... paperboatlab/paperboat
  - Signer workflow: .github/workflows/package.yml@refs/tags/v0.18.0
```

The command fails for a file that was built anywhere else, even by another workflow of Paperboat.

## See also

- **Topics:** [[guides/install/linux|Install on Linux]], [[guides/install/macos|Install on a Mac]], [[guides/install/update|Update Paperboat and the apps]]
