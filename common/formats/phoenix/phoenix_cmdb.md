# CMDB store

A small store of older Phoenix SecureCore firmware with chunks of bytes and strings. Its meaning isn't known.

- **Code:** `phoenix_cmdb.h` has the structure, `phoenix_cmdb.cpp` the parser, `phoenix_cmdb_tests.cpp` the tests.
- **Items:** one item for the store, without children. Its header includes the chunks, and the strings are its body.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `CmdbStore` | | CMDB store |

## Where it is

In an NVRAM volume, next to the other stores.

## Example

```
Name                  Type
Phoenix CMDB store    CMDB store
```

## Layout

| Offset | Size | What |
|--------|------|------|
| 0 | 4 | `CMDB` |
| 4 | 4 | size of the header |
| 8 | 4 | size of the header and the chunks |
| 0Ch | | chunks, then strings |

The store always takes 100h bytes.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| CMDB-001 | error | Phoenix CMDB store candidate at offset ... has invalid TotalSize ..., skipped | the header and the chunks don't fit in the store. Its bytes are part of the padding around it then |
