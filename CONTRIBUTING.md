# Contributing

Thanks for taking a look at CedarDB. This project is a small distributed
key-value database written in C, with storage, coordinator, sharding, and
rebalance planning components.

## Development Setup

Build everything:

```sh
make
```

Run the test suite:

```sh
make test
```

Clean generated files:

```sh
make clean
```

## Pull Requests

- Keep changes focused and describe the user-visible behavior they affect.
- Add or update tests when changing storage, routing, protocol handling, or
  rebalance behavior.
- Run `make test` before opening a pull request.
- Do not commit generated binaries, object files, or runtime `data/` contents.

## Code Style

- Use C11-compatible C.
- Keep warnings clean under the repository's existing `-Wall -Wextra -Werror`
  build flags.
- Prefer small helpers near the module they support over broad shared
  abstractions.
