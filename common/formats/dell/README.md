# Formats of Dell

Dell keeps the hashes of the flash in a volume of its own, which holds tables in place of files, and its settings in
stores of its own.

## Which format leads to which

- The volume starts with a [record table](dell_record_table.md), where other volumes have their first file.
- The [hash tables](dell_hash_table.md) and the [SIST blocks](dell_sist_block.md) follow. Each has a
  [signature](dell_signature.md) in the 40h bytes in front of it.
- The [volume hash table](dell_volume_hash_table.md) is in a file of the volume the machine starts from. It has the
  hashes of other volumes, and nothing points to it.
- The [DVAR stores](dell_dvar.md) are in raw files and between the volumes, and nothing points to them.
- The [WLAN firmware](dell_wlan_firmware.md) entries fill the raw section of the file WlanFw, one after another.
- The [component list](dell_component_list.md) fills the raw section of a file of its own, one record after another.

## Formats

| Format | What it is |
|--------|------------|
| [Dell record table](dell_record_table.md) | table at the start of the volume, whose records are not known |
| [Dell hash table](dell_hash_table.md) | flash ranges with their hashes, and the codes that find the damage in a page |
| [Dell volume hash table](dell_volume_hash_table.md) | the hashes of whole volumes, without their addresses |
| [Dell SIST block](dell_sist_block.md) | signed block whose content is not known |
| [Dell signatures](dell_signature.md) | signature in front of the hash tables and the SIST blocks |
| [Dell DVAR store](dell_dvar.md) | variables with inverted numbers |
| [Dell component list](dell_component_list.md) | the firmware components of the machine, with their versions |
| [Dell WLAN firmware](dell_wlan_firmware.md) | Wi-Fi firmware packed with XZ |
