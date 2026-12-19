# Security

ink runs as root on the Kobo and reads files from outside: books, OPDS feeds, network replies and whatever a computer
puts on its storage. A bug in any of that is a bug in the whole device.

## Reporting a vulnerability

Please don't open a public issue. Use
[private vulnerability reporting](https://github.com/paperless/ink/security/advisories/new) on GitHub. Fixes go to the
latest code on `main`.

## What's already known

- **A computer you connect the Kobo to can replace ink.** ink runs from the Kobo's storage, by design.
  [INSTALL.md](INSTALL.md#trusting-the-computers-you-connect-to) explains what that means.
- **AI keys** are moved off storage into a file only root can read, and are only sent to their provider.
- **PDF and CBZ pages** are drawn by MuPDF in a separate process that gives up root first.

## What runs automatically

| When | What |
|---|---|
| Every commit, with `git config core.hooksPath .githooks` | gitleaks scans the staged changes for secrets |
| Every push and pull request | gitleaks scans the history, Trivy looks for known-vulnerable dependencies, and the host tests run under AddressSanitizer and UBSan |
| Weekly | Dependabot checks the GitHub Actions and the Python build tools |

The C libraries and data that `zig build` fetches are pinned by checksum in `build.zig.zon` and `tools/assets.txt`. No
scanner reads those, so they're updated by hand.
