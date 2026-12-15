# Security Policy

## Supported Versions

Only the current `main` branch is supported with security updates.

## Reporting a Vulnerability

Please do **not** open a public GitHub issue for security vulnerabilities.

Instead, report vulnerabilities privately using **GitHub Security Advisories** (*Security > Advisories > Report a vulnerability* in this repository) with:
- A description of the issue and affected files/components
- Steps or a proof-of-concept to reproduce
- Any suggested fix or mitigation

## Scope Notes

- `coop_master_host` is disabled (`""`) by default; internet server list and NAT traversal endpoints are only contacted when explicitly configured by the user or server host.
- Official or third-party compiled releases should be verified separately from source builds.
