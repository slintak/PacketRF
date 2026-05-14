# Why `tests/cbor` exists

These are not tests of TinyCBOR internals. We guard that our TinyCBOR usage
keeps the same behavior.

When we upgrade TinyCBOR, these tests should immediately catch PacketRF regressions
in what we accept/reject and how values are encoded/decoded.
