# Security Policy

## Supported Versions

CedarDB is currently an early-stage project. Security fixes are expected to
land on the main development branch.

## Reporting A Vulnerability

Please do not open a public issue for a vulnerability report. Instead, contact
the repository owner privately through GitHub so the issue can be reviewed
before details are published.

When reporting, include:

- The affected component or command.
- Steps to reproduce the issue.
- Any logs, inputs, or configuration files needed to understand the impact.

## Scope

The current TCP and HTTP interfaces are intended for local development and
trusted networks. The HTTP API has no TLS or authentication yet.
