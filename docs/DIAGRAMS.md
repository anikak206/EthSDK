# Pictorial overview

Static SVG diagrams for a quick visual read of the repository. They are checked
in under `docs/images/`, so GitHub renders them without Mermaid or any build
step. The editable Mermaid source of the architecture diagram stays in
`README.md`.

## Architecture

![EthSDK-Lab architecture](images/architecture.svg)

Apps and tools call the C11 libraries; the libraries drive `ethsim`, the
userspace NIC model. The public SDK remains version 0.2.0 / ABI 1.

## Packet and interrupt path

![Packet and interrupt path](images/packet-path.svg)

Top: pcap or AF_PACKET input is parsed, checksummed and reduced to flow keys and
anomaly flags. Bottom: SDK TX goes through the descriptor rings and loopback,
then ICR is latched and a coalescer decides when to fire the IRQ callback.

## Automation and CI flow

![Automation and CI flow](images/automation-flow.svg)

The three Bash entry points produce a support bundle locally, and the same
commands are enforced by six CI jobs. The final green commit is tagged
`v0.6.0`.

For measured numbers behind the coalescing knobs, see
[PERFORMANCE.md](PERFORMANCE.md); for script usage, see
[AUTOMATION_GUIDE.md](AUTOMATION_GUIDE.md).
