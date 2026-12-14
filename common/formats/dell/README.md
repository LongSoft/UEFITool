# Formats of Dell

Dell keeps the hashes of the flash in a volume of its own, which holds tables in place of files.

## Which format leads to which

- The volume starts with a [record table](dell_record_table.md), where other volumes have their first file.
- The [hash tables](dell_hash_table.md) and the [SIST blocks](dell_sist_block.md) follow. Each has a
  [signature](dell_signature.md) in the 40h bytes in front of it.

## Formats

| Format | What it is |
|--------|------------|
| [Dell record table](dell_record_table.md) | table at the start of the volume, whose records are not known |
| [Dell hash table](dell_hash_table.md) | flash ranges with their hashes, and the codes that find the damage in a page |
| [Dell SIST block](dell_sist_block.md) | signed block whose content is not known |
| [Dell signatures](dell_signature.md) | signature in front of the two above |
