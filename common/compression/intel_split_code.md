# Intel split code

Some Intel firmware prepares a volume before packing it with LZMA: the operands of its x86 code go into a stream of
their own, and the rest of the code, the relocations and all other data into streams of theirs. Each of
them packs better alone than mixed with the others. `intel_split_code.cpp` puts the data together again.

## Where it is found

In compressed sections with the customized compression (type 2) and Intel's legacy LZMA header: a section header
of 4 bytes in front of the normal LZMA header. It is a copy of the header of the first section inside, so it has
the size of the data in 3 bytes and the type of the section in one. In front of a container the type is 0, which
isn't the type of any section, and the size is the one of the joined data, like the size in the header of the
compressed section. The container is what LZMA unpacks.

The joined data is parsed like the data of any other compressed section, and its info says "Intel legacy LZMA
with split code".

## Container

| Offset | Size | Field |
|---|---|---|
| 0h | 4 | Size of the container |
| 4h | 4 | Size of the joined data |
| 8h | 3 | Offset of the opcode table |
| Bh | 1 | Unknown, 1 |
| Ch | 2 | Offset of the data |
| Eh | 2 | Offset of the code table, or 0 without 64-bit code |
| 10h | 4 | Offset of the 32-bit code |
| 14h | 4 | Offset of the operands of the 32-bit code |
| 18h | 4 | Offset of the relocations |
| 1Ch | 4 | Size of the joined 32-bit code |
| 20h | | Pieces, 4 bytes each, up to the code table, or up to the data without one |
| | 18h | Code table, only with 64-bit code |
| | | Data, code, operands, relocations, opcode table |

The streams follow each other without gaps. A container holds code of one kind:
- **64-bit code:** the code table says where the code and its operands are. Both offsets of the 32-bit code are the
  offset of the 64-bit code, and the size of the joined 32-bit code is 0.
- **32-bit code:** there is no code table, and the fields at 10h to 1Ch say where the code is.
- **No code:** a container can also hold only data, in a single piece.

A container with code of both kinds isn't known, and isn't joined.

**A piece** is its size in 3 bytes and its kind in one. The joined data is made of the pieces in their order, and
each one takes the next bytes of its stream:

| Kind | Meaning |
|---|---|
| 00h | Its place says the kind: data, code, data, relocations, and again from the start |
| 01h | End of the pieces |
| 02h | Data |
| 05h | 32-bit code in a container with 64-bit code, which isn't known |
| 06h | 64-bit code |
| 10h | Relocations |

In a container with 64-bit code every piece has a kind of its own. In one without, every piece has kind 00h but
the end. Its code and relocation pieces aren't empty, but a data piece can be, when the code goes on behind
relocations.

**Code table**

| Offset | Size | Field |
|---|---|---|
| 0h | 4 | Unknown, 1 |
| 4h | 4 | 0 |
| 8h | 4 | Offset of the code |
| Ch | 4 | Offset of the operands |
| 10h | 4 | Size of the joined code: the code and the operands together |
| 14h | 4 | 0 |

## Operands

The code of all pieces is joined as a whole, and then cut into the pieces. An instruction can begin in one piece
and end in the next. Some bytes can be left at the end of the code, which no piece takes.

It is read as instructions of its kind, 32-bit or 64-bit, from the first byte to the last one, also where it is
data. The opcode table
says what follows each opcode. The operands are the values of 4 and 8 bytes; all else is in the code, and so are
the last 2 bytes of a far pointer.

**Opcode table:** a UINT16 for each opcode of one byte, then one for each opcode behind 0Fh, then 8 for each group.

| Bits | Meaning |
|---|---|
| 0 | Undefined: nothing follows the opcode |
| 1 | A ModRM byte follows |
| 2 | A group: bits 5:3 of the ModRM byte select one of its 8 entries, whose bits are added to these |
| 3 | The ModRM byte can ask for a SIB byte and a displacement |
| 4 | A value follows |
| 5 | A distance follows, as calls and jumps have it |
| 6 | An address follows, of 8 bytes in 64-bit code and 4 in 32-bit code, or 2 with the prefix 67h |
| 7 | A far pointer follows, of 6 bytes, or 4 with the prefix 66h |
| 11:8 | The number of the group |
| 13:12 | Size of the value: 1 for 1 byte, 2 for 2 bytes, 3 for the size that the prefixes ask for |
| 15:14 | Size of the distance: 1 for 1 byte, 3 for 4 bytes, or 2 with the prefix 66h |

A value of size 3 has 4 bytes, or 2 with the prefix 66h and without REX.W. Two opcodes aren't as the table says:
- B8h to BFh have a value of 8 bytes with REX.W.
- C8h has a value of 3 bytes.

At most 5 prefixes belong to an instruction, and in 64-bit code a REX prefix behind them. With the prefix 67h an
instruction has 16-bit addressing: no SIB byte, and displacements of 1 or 2 bytes. A byte behind 0Fh that the table
marks undefined doesn't belong to the instruction: the 0Fh stands alone, and that byte begins the next one.

**Relative operands** are stored as the addresses they lead to: 10000000h, the offset of the end of the operand
in the joined code, and the operand itself are added up. These are the distances of 4 bytes, and in 64-bit code
each displacement without a register, whether the ModRM byte or a SIB byte asks for it. A value behind the
displacement isn't counted. In 32-bit code such a displacement is an address, which is stored as it is.

## Checks

The data is joined only if everything fits: all sizes and offsets above, and both streams of the code, which have
to be used up together with the last instruction. If it doesn't, the container stays as it is and is parsed as
the data of the section. The section then has a message that the size in its header differs (SEC-017).

## Splitting it again

Changed data is split like the container it was joined from: into pieces of the same kinds and sizes, with the same
table of opcodes. Only the two streams of each piece of code have other sizes when other instructions stand in it.
The sum of both is the size of the piece, so the container keeps its size. Data that has another size, or whose last
instruction goes on behind the end of a piece, can't be split.
