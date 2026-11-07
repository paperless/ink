# Security

## Reporting a vulnerability

Please don't open a public issue. Use [private vulnerability reporting](https://github.com/paperless/ink/security/advisories/new) on GitHub.

ink is a personal project with no releases or support, so I can't promise a timeline. Only the latest code on `main` gets fixes.

## How this project stays secure

Scanners catch what sits outside the code (git history, dependencies). AI review catches logic bugs (a missing ownership check, auth that lives only in middleware). Neither replaces the other, so each layer runs at a different moment.

| When | What | How |
|---|---|---|
| Every commit | Secret scan of staged changes | gitleaks pre-commit hook (`.githooks/pre-commit`) |
| Every PR | Secret scan of history; known-vulnerable dependencies and misconfig | `.github/workflows/security-scan.yml` (gitleaks + Trivy), Dependabot |
| Before opening or merging a PR | AI security review of your diff | `/claude-security` → "Scan changes" |
| Before publishing, or after touching install, boot, TLS or parsers | Full multi-agent audit | `security-audit`, in a sandbox, 2+ runs |

Coding agents follow the security rules in `AGENTS.md`. When an agent keeps making the same kind of mistake, add a rule there.

## Every commit: gitleaks hook

On a fresh clone, turn it on with `git config core.hooksPath .githooks`.

Needs `brew install gitleaks`. Without it the hook warns and lets the commit through; CI still catches it.

## Before opening or merging a PR: scan your diff

Run on your branch before you open or merge the PR:

```
/claude-security scan my branch at high
```

- Use `high` effort for feature-sized changes; `medium` is fine for small ones.
- It reviews only what the diff touches. Problems elsewhere need a codebase scan.
- Results land in `CLAUDE-SECURITY-<timestamp>/` (git-ignored). "Suggest patches" turns findings into patch files you apply yourself.
- **Your own diffs, or contributors you trust, only.** It runs with your permissions, and checking out someone's branch applies that branch's `.claude/` settings, hooks and `CLAUDE.md`. A malicious PR could run code on your machine.
- For a tiny change, a plain prompt is enough: *"Review this diff for security vulnerabilities. Name the file and what an attacker gets."*

## Before publishing, or after touching install, boot, TLS or parsers: full audit

Use Cloudflare's `security-audit` skill. Ask for it explicitly, or it stays in guidance mode:

```
Run a full security audit of this codebase.
```

- **It needs a sandbox to prove bugs.** It won't run project code without an OS-enforced sandbox (no network, empty environment, resource limits). Without one, findings come back as "needs validation" rather than proven. [sandbox-runtime](https://github.com/anthropic-experimental/sandbox-runtime) is one option.
- **Check the run was complete.** Its report marks incomplete runs. Look at the coverage ledger and run metadata in the output folder to confirm hunters and verifiers actually ran.
- **Run it at least twice.** One full run finds roughly half the bugs, and runs differ.
- Output goes to `~/security-audit-skill/<repo>/run-N/`, outside the repo.
- It costs real time and money, so it's for milestones, not every PR.

## When a secret leaks

1. **Rotate it at the provider first.** Deleting it from the code, or even from git history, doesn't un-leak it.
2. Remove it from the code and load it from the environment.
3. Rewriting history (`git filter-repo`) is optional and mainly matters for public repos. It never replaces rotation.
4. Add the finding's fingerprint to `.gitleaksignore` so CI stops failing on the rotated key.

## Maintenance

- Nothing automatic watches the C libraries and data ink fetches through `build.zig.zon` and `tools/assets.txt`, because Dependabot and Trivy can't read them. Check for security releases of Mbed TLS, HarfBuzz, SheenBidi and stb every few months, and refresh `ca-bundle.pem`. See the README for moving a pin.
- ink runs from USB storage as root by choice, so a computer it's connected to can take it over. `INSTALL.md` says so.
- Dependabot bumps dependencies and `actions/checkout`. The gitleaks and Trivy versions in `security-scan.yml` are pinned by version and SHA-256 and bumped by hand: pick a release at least 7 days old (matching Dependabot's 7-day cooldown) and update both values together from its checksums file. Never use Trivy v0.69.4 (a malicious release from the March 2026 supply-chain attack).
- Turn on Dependabot alerts and security updates in Settings → Code security.
