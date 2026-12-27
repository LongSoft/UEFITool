# Formats of HP

The business laptops and desktops of HP verify the flash before the BIOS runs. Most formats in this folder hold
signed data for that. The others are blocks that the BIOS itself uses.

## Which format leads to which

- **The controller verifies ranges of the flash.** The [firmware of the controller](hp_controller_firmware.md)
  holds the key, and the [range tables](hp_range_table.md) hold the ranges and their signatures. The table stands
  in front of the range it is about.
- **Newer machines have a hash of every part of the flash.** The [hash table](hp_hash_table.md) holds them, and
  the keys of the controller firmware [sign](hp_hash_table_signature.md) that table.
- **The main volume and the boot block have signatures.** The [signature page](hp_signature_page.md) holds the
  signatures of the main volume, and the [boot block](hp_boot_block.md) behind it has its own in its header. Both
  are made with the key that a file in one of the volumes holds, see [HP signatures](hp_signature.md).
- **Older machines have the signature in the main volume itself.** It [stands](hp_volume_signature.md) in front of
  the [version block](hp_version_block.md) at the end. The key is in the volume with the boot block.
- **Older machines have a packed [copy of the boot block](hp_boot_copy.md)** with a signature. The firmware writes
  the boot block from it once.
- **Consumer machines sign the volume that is packed in the main one.** The [blocks](hp_volume_blocks.md) at the
  end of the main volume hold the signatures, and files in the packed volume hold the keys.
- **The BIOS keeps its boot part twice.** The [copy difference table](hp_copy_table.md) lists where the second copy
  differs.

## Formats

| Format | What it is |
|--------|------------|
| [HP firmware of embedded controllers and Super I/O chips](hp_controller_firmware.md) | holds the key for the range tables |
| [HP signed range table](hp_range_table.md) | flash ranges with their signatures |
| [HP flash hash table](hp_hash_table.md) | flash ranges with their hashes |
| [HP flash hash table signature](hp_hash_table_signature.md) | two signatures of that table, and the version of the BIOS |
| [HP signature page](hp_signature_page.md) | signatures of the main volume |
| [HP boot block](hp_boot_block.md) | backup of the boot block, or its signature |
| [HP signatures](hp_signature.md) | how the signatures of the main volume and the boot block are verified |
| [HP copy difference table](hp_copy_table.md) | differences between the two copies of the boot part |
| [HP ROM layout table](hp_rom_layout.md) | map of the flash, in a file |
| [HP flash log](hp_flash_log.md) | log of the BIOS updates |
| [HP version block](hp_version_block.md) | version of the BIOS at the end of a volume |
| [HP volume signature](hp_volume_signature.md) | signature of the volume with that block |
| [HP boot block copy](hp_boot_copy.md) | signed copy of the boot block in older firmware |
| [HP $HS2, $HCS and $HSS blocks](hp_volume_blocks.md) | signatures and a checksum of a volume in consumer machines |
