# Check a download

Do this before you install a downloaded file, if you want proof that Paperboat's release workflow built it.

## Steps

1. Install the [GitHub CLI](https://cli.github.com/).
2. Run, with your file's name:

   ```sh
   gh attestation verify paperboat-cli-*.x86_64.rpm --repo paperboatlab/paperboat \
     --signer-workflow paperboatlab/paperboat/.github/workflows/package.yml
   ```

## What you see when it worked

The command prints the workflow and the commit that built the file. It fails for a file any other workflow made.

## Variations

- **Checksums.** Each release lists the SHA-256 of its files in `SHA256SUMS`: `sha256sum -c SHA256SUMS --ignore-missing`.

## If it doesn't work

The packages themselves are not signed. If the check fails, download the file again from the [releases page](https://github.com/paperboatlab/paperboat/releases).

## See also

- [Install on Linux](linux.md)
- [Install on a Mac](macos.md)
