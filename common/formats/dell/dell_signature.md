# Dell signatures

The signature in front of Dell's [hash tables](dell_hash_table.md) and [SIST blocks](dell_sist_block.md).

- **Code:** `dell_signature.h` and `dell_signature.cpp` verify it, `dell_signature_tests.cpp` has the tests.
- **Items:** none of its own. The signature is the start of the table's header.

## Where it is

The 40h bytes in front of a table, at the end of the page before it.

## Example

The Security tab shows for each table:

```
Dell hash table found at base FC0h
ECDSA signature:
...
Signature: valid
```

## Layout

Two numbers of 20h bytes each, highest byte first.

## How it is found

By the table behind it.

## What is verified

It is an ECDSA signature over the curve P-256 with a SHA-256 hash of the whole table behind it.

## Messages

| Number | Meaning |
|--------|---------|
| DELL-001 | the signature doesn't fit the table |

## Decisions

- **The key is built in**, because no image holds it.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

A signed table can't change without the private key.
