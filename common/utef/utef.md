# UTEF, the UEFITool Exchange Format, version 1

The format in which UEFITool, UEFIExtract and UEFIBuild tell each other, and any other program, what is in an
image, what was found in it, what to change, and what came of it.
[UEFIEmulate](https://github.com/LongSoft/UEFIEmulate), a program that runs the drivers of an image in an emulator,
says in it what they did. It is made for programs and agents: one JSON object per line for everything that is said,
and one binary file for all bytes.

- **This text** says what writers write, what readers accept, and what they refuse.
- **The long text** says the same in more detail. It is `spec/utef.md` in the
  [UTEF repository](https://github.com/LongSoft/UTEF), which also has readers of the format in several languages.
  This text is derived from it, and where the two differ, the long one is right.
- **Schema:** `utef.schema.json` has every kind of line, every field and every fixed name that the programs write.
  Some lists of names can grow without a new version, see [Names](#names).
- **Examples:** `examples/` has small streams that show each rule, most of them about one small image. Those in
  `examples/refused/` have to be refused, and `vectors.json` says what a reader has to answer about each file, see
  [Tests](#tests).

## Streams

A stream is text in UTF-8, without a byte order mark. Each line is one JSON object, without anything around it, and
ends with a line feed, also the last one. There is no carriage return in a stream.

```
{"kind":"start","format":"utef","version":1,"content":"tree","program":"UEFIExtract",...}
{"kind":"item","path":"0.0.1","type":"file","subtype":"freeform","number":2,"at":544,"header":24,"body":41,...}
{"kind":"message","level":"info","code":"VOL-003","text":"...","item":{...}}
{"kind":"end","exit":"done","exit_code":0}
```

- **First line:** `start`. **Last line:** `end`. Without it the stream was cut off, and a reader refuses it.
- **Order:** in a tree, a message comes behind the item it is about, and in a run, a line comes behind the module
  it is about. A `problem` stands directly behind `start`, with only `end` behind it. The changes of a list and the
  patches of a change are applied in their order, and the data of the items lie in the order of theirs. Nothing
  else depends on the order of the lines, and nothing on that of the fields in a line.

| Content | What it says | Written by | Meant for | Its lines |
|---|---|---|---|---|
| `tree` | the items of an image, and the messages about them | UEFIExtract, UEFITool | UEFIEmulate | `item`, `message` |
| `findings` | only messages | any program | UEFITool | `message` |
| `changes` | what to change | UEFITool, any program | UEFIBuild, UEFITool | `change` |
| `outcome` | what changes lead to | UEFIBuild | any program | `remark`, `resolved`, `refusal`, `question`, `note`, `log`, `message` |
| `run` | what a driver did | UEFIEmulate | UEFITool, for its messages | `module`, `call`, `interface`, `variable`, `handler`, `access`, `code`, `hob`, `service`, `made-up`, `state`, `message` |

Every content can also have a `problem`. A line of another kind refuses the stream. So far UEFITool and UEFIBuild
read only `changes`.

### Several streams

Behind the `end` of a stream the `start` of another one can follow, in a file as in a pipe, as from a program that
goes on answering. A reader takes them one by one. A program that wants only one refuses the second `start` and all
that follows. An empty file has no stream in it, and nothing is wrong with it.

What is wrong with a stream refuses either only this one, or everything behind it too:
- **The frame:** a line that doesn't begin with `{` and end with `}`, an empty one, one without its line feed, a
  carriage return, a `start` anywhere but at the beginning or directly behind an `end`, or a stream without `end`.
  Nobody can tell where the next stream begins then, so this stream and everything behind it are refused. The
  complete ones before it stand.
- **The content:** everything else, wrong JSON among it. Only this stream is refused, and a `start` directly behind
  its `end` begins the next one. A line with wrong JSON, or one that is too long or nested too deep, is neither a
  `start` nor an `end`, whatever its `kind` says. One that is only wrong in what it says, such as in its `version`,
  is one.
- **Behind an `end`,** a line that is no `start` makes everything from there on something that isn't read, also
  each `start` in it. That is a warning, whatever is wrong with the line, and the streams before it stand.
- **A list of changes** can only be applied if it is alone in its file or pipe. If another stream stands in front
  of it or behind it, of whatever content, nothing is applied, as nobody can tell what was meant. If something that
  is no stream stands behind its `end`, the list is applied, and the outcome has a `remark` about it, of the level
  `info` and without a `line`.
- **In front of the first `start`,** any line refuses everything.

### Start and end

| Field of `start` | What it is |
|---|---|
| `format`, `version` | `"utef"` and 1. Always there |
| `content` | one of the table above. Always there |
| `program`, `program_version` | who wrote the stream, such as `"UEFIExtract"` and `"0.42.0"`. Only in `changes` they can be missing, and then both |
| `image` | `{"sha256","size"}` of the whole image that the stream is about |
| `data` | the same for the data file, if one was written. Only in a `tree`, and only beside `image` |
| `list` | `{"form","sha256"}` of the list of changes, only in an `outcome`: `form` is `utef` or `text`. Always there if a line has the field `line` |
| `plan` | `true` if no image was to be written, only in an `outcome`. It has no other value |

| Field of `end` | What it is |
|---|---|
| `exit` | the result in a word, see below |
| `exit_code` | the exit code of the program. The numbers differ between programs, the words don't. A program that goes on running writes 0 with `done` |
| `new_image` | `{"sha256","size"}` of the image that was saved. Only in an `outcome` with `done`, and always there then, unless it was a `plan` |

| `exit` | What it means |
|---|---|
| `done` | the work is finished |
| `wrong-arguments` | the program was called wrongly |
| `wrong-list` | the list of changes has a mistake, or is for another image |
| `wrong-file` | a file can't be read or written, or one that the list names isn't what the list says about it |
| `refused` | the image would be damaged, or has no room. No option allows it |
| `open-questions` | something is open that only the user can decide |
| `nothing-to-change` | the list changes nothing |
| `no-memory` | there wasn't enough memory |
| `ended-otherwise` | the program ended for another reason |

- **The image** is always named in `tree`, `findings` and `outcome`, unless a `problem` says why there is none. A
  `run` names it if a line points to an item, and `changes` do if one of them names an item by its place.
- **A reader compares the image first** and refuses the stream if it has another one. For the stream that names a
  data file, the first bytes of that file are the image too. A reader without the image refuses a stream that names
  one if it has to look for items in it or to apply it, and one without the tree of the image refuses `findings`,
  an `outcome` or a `run` if it has to look for items. One that only shows or saves the stream can take it.
- **`problem`** has a `text`: something kept the program from its work, such as a file that can't be read. There is
  at most one, and `end` has an `exit` other than `done` then. A list of changes with a `problem` is refused.
- **The result:** `end` has both `exit` and `exit_code` in every content but `changes`, where it has neither. A
  list of changes with one of them is refused.
- **A tree that wasn't finished** has no items, only a `problem`. The lines of `findings` and of a `run` that ended
  with something else than `done` stand, and an `outcome` is complete with any `exit`. `findings`, a `run`,
  `changes` and an `outcome` whose `exit` needs none can have no lines at all between `start` and `end`.

## Values

| Value | Form |
|---|---|
| Size, offset, count | a whole number from 0 to 2^53 - 1 |
| `version`, `line`, `tail`, `alignment`, `packed_size`, and the `id` of a module | a whole number from 1 to 2^53 - 1 |
| Type of a file or a section | a whole number from 0 to 255. The one of a HOB goes up to 65535 |
| Address, or value of the processor or chipset | a string in hex digits: `"0xfff0b760"`, without leading zeros, with up to 16 digits. Zero is `"0x0"`. Many JSON readers can't keep 64 bits in a number |
| Bytes | a string of two hex digits for each: `"0001ff"` |
| SHA-256 | the same, with 64 digits |
| GUID | a string in capital letters: `"8C8CE578-8A3D-4F1C-9935-896185C32DD3"` |
| Fixed name | words of lower-case letters and digits with hyphens: `"dxe-driver"`, `"ffs2"` |
| Code of a message | words of letters and digits with hyphens: `"VOL-012"` |
| Path | the rows from the root on, without leading zeros, each up to 2^53 - 1: `"0.0.1"` |
| Text | any string that isn't empty |

- **What isn't there** is left out. A known field is never `null`, an empty string, an empty list or an empty
  object. Only the `bytes` of a HOB or a variable and the `buffer` of a `state` can be empty.
- **Hex digits** are lower-case, those of a GUID are capital letters.
- **Fixed names** never change, whatever the programs show to people. What a reader does with one that it doesn't
  know is in [Names](#names).
- **Texts** are for people, and can be worded differently in any version. A text can come from the image: what
  can't be read as UTF-8 or UTF-16 becomes U+FFFD. So no reader looks for an item by its text, or reads facts out
  of one.
- **The same input gives the same output:** a stream has no dates, no absolute paths and nothing random, so streams
  can be compared and kept.
- **`at`** is where something begins: in the data file for an item and its `inner`, in the image for
  `image_ranges`, in the new image for `written`, and as [Places](#places) says in a `place`.
- **`number`** is the type of a file or section, of the section that a change means, or of a HOB, and in a `call`
  or a `handler` the number of the SMI or the notification.

### Names

Firmware brings new types of items all the time, so a reader gets names that are newer than it is. In these fields
it takes any name that has the form of one:
- **`type`, `subtype` and `packing`** of an item, and the `type` of an object that points to one;
- **words of a report:** `reason` and `error` of a `refusal`, `risk` of a `question`, `result` of a `log`, `how` of a
  `handler` and `ending` of a `call`. Only the name `needs-version3` of a draft is refused as an `error`.

In every other field a name that the reader doesn't know refuses the stream, and in `changes` it does so everywhere,
also in the fields above.

- **A new name stays as it is.** A reader compares it as it is written, gives it on as it is written, and never puts
  `unknown` in its place, as two new names would be the same then. It can say beside the name whether it knows it.
  Writers use `unknown` for a `subtype` or a `packing` that has no name.
- **Fields of a new type:** the lists `first-type` and `first-type-with-subtype` of the schema have the types that
  version 1 began with, and those of them that always have a `subtype`. These lists never change. Only for types in
  them a reader checks that `number`, `guid`, `microcode` and `subtype` are there or missing as [Items](#items) says.
  One of them without a `subtype` can get its first one later, so that is never wrong. For every other type a reader
  checks only the form of these four fields, also if it knows the type.
- **What is a file, a section, a volume or microcode** is in the list `kinds-of-items`, which grows with the types.
  A field alone doesn't show it: an item of an unknown type with a `number` doesn't have to be a file or a section.
- **A new word in a report** is none of those that a rule names. So with a new `reason` there is no `error`, with a new
  `error` no `missing`, with a new `how` no `guid`, and with a new `ending` a `reason` and no `status`.
- **A program that judges a report** names the words that it doesn't know, and never counts them as good. One that
  starts UEFIBuild again asks its user before it allows a `risk` that it doesn't know.

### Strict JSON

Every reader has to refuse the same streams, so all of these refuse one, also in a field that the reader skips:
- a field that is twice in an object, compared without escapes: `{"a":1,"\u0061":2}`;
- a number with a sign, a fraction or an exponent, or one larger than 2^53 - 1;
- half of a character, such as `\ud800` without the other half behind it, and bytes that are no UTF-8;
- a control character in a string without an escape, and white space other than spaces and tabs;
- `NaN`, comments, a comma behind the last value, and whatever else isn't JSON.

Many JSON libraries let some of these through: they keep the last one of two equal fields, or take `1e2` for 100.
Such a library can't be used as it is. Only the line feed ends a line. Functions that split a text into lines often
do it at U+0085, U+2028 and U+2029 too, which can be in a string.

## Items

A line `item` for each item of the tree. An item comes behind the one around it, and items next to each other come
in the order of their rows, which begin at 0 and have no gaps. The first item is the root, whose bytes are the
whole image: its `path` is `"0"`, its `at` is 0, and it has no `packing`, `inner` or `alignment`.

| Field | What it is |
|---|---|
| `path` | the rows that lead to the item, from the root on. Always there |
| `place` | where it lies in the image, see [Places](#places). Always there |
| `type` | what it is, such as `volume`, `file` or `section`. Always there. A reader takes [new ones](#names), and then doesn't check for which types the fields below are |
| `subtype` | its variant, such as `ffs2`, `dxe-driver` or `pe32`. Only for types that have some, and then always |
| `number` | the type in the header of a file or section, such as 7 for a DXE driver. Only for these two, and then always |
| `guid` | the GUID of a file, of a volume with an extended header, of a GUID-defined section, or the subtype GUID of a freeform section. Only for these three types |
| `name` | what the tree shows as its name. Only for items without a `guid`. For a partition or an entry it comes from the image |
| `text` | what the tree shows next to the name, such as the name of a driver |
| `at` | where its bytes begin in the data file. Always there |
| `header`, `body`, `tail` | the sizes of its parts, which lie one behind the other from `at` on. The first two are always there, and a `tail` of 0 is left out |
| `alignment` | how many bytes behind it belong to it as alignment. Left out if there are none, or if the writer doesn't tell |
| `packing` | how the body is packed: `efi11`, `tiano`, `lzma`, `lzma-intel-legacy`, `lzma-x86`, `gzip`, `zlib`, `brotli`, `lzma-split-code`, `lz4`, `zstd`, `xz`, `huffman`, `xor`, `chunks` or `unknown` |
| `inner` | `{"at","size"}` in the data file: where the items in it lie, if that isn't its body |
| `image_ranges` | one or two `{"at","size"}` in the image, for an item in joined data, see below |
| `continues` | for the rest of an item whose data is joined: an object that [points](#pointing-to-an-item) to that item |
| `address` | where the processor sees its first byte. Only if it has one address from the start on |
| `microcode` | the CPU ID that the header of a microcode update names, such as `"0x906ea"`. Only for `intel-microcode` and `amd-microcode`, and then always |
| `coverage` | what hashes and signatures cover of it: all three fields are always there. `amount` is `partial` or `full`, `by` is `hash` or `signature`, and `result` is the worst one: `invalid`, then `not-verified`, then `valid`. Of equal results a signature comes first, then what covers all of it |
| `info` | the text of the information panel, if it was asked for |

- **The root** is the item with the path `0`. It begins at 0, its three parts together are the whole image, and its
  `place` is that one range. It has no `packing`, `inner` or `alignment`. In a capsule its header is that of the
  capsule.
- **One item for a place and a type:** no two items have the same `place` and the same `type`, and at most one of
  the items at a place has an `inner`. So a line can point to an item without counting. An item that is all there
  is in the one around it, and of the same type, such as a padding that fills another one, is one item with it: a
  writer leaves out the inner one, and gives its messages and its items to the outer one.
- **Items in an item** lie in its `inner`, or in its body if there is none, one behind the other in the order of
  their rows. They never overlap, also not with their `alignment`, and no two begin at the same offset. An item can
  be empty, also at the very end of what it lies in or right behind another one. Bytes that no item has are allowed
  anywhere.
- **Packed data:** an item with `packing` and `inner` was unpacked. One with `packing` and without `inner` wasn't,
  and a message says why. Items that were found in its packed bytes as they are lie in its body. A method that the
  writer has no name for is `unknown`.
- **Packed without compression:** the bytes of `xor` data are combined with a key from the header of the item. Data
  in `chunks` lies in the body in pieces, in another order or with other data between them, and `inner` has them
  put together. It can be smaller than the body, or larger, as pieces can be missing or filled up.
- **Joined data:** an item with `inner` and without `packing` has data that goes on at another place of the image.
  `inner` is all of it in one piece: its header, body and tail, and behind them the rest.
  - The rest is an item too, in the item that has these bytes in the image. It has the same `type`, names the first
    item in `continues`, and has only a body, without items in it. Each joined item has exactly one.
  - The items in joined data have `image_ranges`, one or two in the order of the image, as their bytes are in the
    image too. No other items have them. In the data the two can have the other order, as the rest can lie in front
    of the item that it continues. A reader doesn't have to check that they are the right ones.
  - Data is joined only directly in the image, never in an `inner`. A writer that can't say where the rest is
    leaves out `inner` and the items in the rest, and says so in a message with the code `items-left-out`.

### The data file

The image as it is, and behind it the data of each `inner`, in the order of the items, without anything between
them or behind the last one.

- An `at` of an item with one range in its `place` is an offset in the image. Every other one lies in unpacked or
  joined data.
- The data file belongs to the stream whose `data` has its hash and size, whatever its name is. A reader refuses
  the stream if the file is missing, has another hash or size, or doesn't begin with the image.
- Without a data file every `at` is the one that it would have there, and has to fit as well.
- One stream of a file or a pipe can have a data file, but not a second one, also if the first one is refused.

### Places

A path and an `at` only hold for the same image and the same version of the program that wrote them. A place is
made to hold for every version, and for every program that unpacks the data the same way.

`place` is a list of ranges, each with `at` and `size`, and with all three parts of the item in it, but not its
`alignment`:
1. The first one is in the image.
2. Each further one is in the `inner` of the item that the ranges before it name.

```
"place":[{"at":120,"size":421},{"at":100,"size":686}]
```

This item has 686 bytes at the offset 100 of what the section at the offset 120 of the image is unpacked to.

- **A reader works out each place:** it is the place of the nearest item around it that has an `inner`, and behind
  it one range, whose `at` counts from the beginning of that `inner`. Without such an item it is one range in the
  image. A reader refuses a tree with another place.
- **A range lies in the data it is in:** `at` + `size` isn't larger than the size of the image or of the `inner`.
  An empty range can lie at the very end. Outside of a tree only the first range is checked, as a finding can point
  into data that the reader didn't unpack.

### Pointing to an item

Every line that points to an item does it with the same object:

| Field | |
|---|---|
| `place`, `type` | always there. An item and the one around it can have the same place, but not the same type too |
| `guid` | if the item has one |
| `path` | a hint for people, which can be missing. A reader checks its form only |

A reader looks for the item with this place, this type, and this GUID if there is one. The order of the tree, where
it matters, is that of the paths, with their rows compared as numbers.

- **Findings, outcomes and runs:** if there is no such item, the reader takes the smallest one around the place,
  and shows that the line is about something in it. So a finding can also point to a few bytes in an item.
  1. An item is around a place if it has as many ranges, all but the last ones are the same, and its last range has
     the last one of the place in it. An empty range can also be at its very end.
  2. Of several, the one whose last range is the smallest is taken, and of equal ones the last one in the tree.
  3. If there is none, the reader leaves out the last range of the place and tries again. The root is around every
     range in the image, so this always finds an item.
- **Messages in a tree** have to point to an item that was there before them. One without `item` can stand
  anywhere.
- **Changes:** the item has to be there exactly. If it isn't, the whole list is refused. A reader that lacks the
  image or its tree can't know, and accepts the list until it is applied.

## Messages

| Field of `message` | What it is |
|---|---|
| `level` | `info`: a fact, nothing is wrong. `warning`: something unusual, unknown, or that can't be checked. `error`: data that contradicts itself or its format. Always there |
| `code` | says which message it is, such as `VOL-012` (see `common/messages.md`) or `no-version`. It is fixed for the program that wrote the stream, and other programs can use the same one for something else. Only `items-left-out` means the same everywhere, see [Limits](#limits). Always there |
| `text` | always there |
| `item` | what it is about, if it is about one item |
| `module` | the `id` of the module it is about. Only in a `run` |

A finding of any program is such a line. It can be in every content but `changes`.

## Changes

A line `change` does what a line of a list of changes does. Both are applied by the same rules, which are in
[changelist.md](../changelist.md).

| Line of a list | `do` | Other fields |
|---|---|---|
| `replace` item file | `replace` | `item`, and `file` or `bytes` |
| `replace` item `body` file | `replace` | the same with `"part":"body"` |
| `insert before`, `after`, `into` item file | `insert` | `item`, `position` with one of the three words, and `file` or `bytes` |
| `remove` item | `remove` | `item` |
| `keep` item | `keep` | `item` |
| GUID type patches | `patch` | `item`, and `patches` |
| `image` SHA-256 | | `image` in the line `start` |

- **`file`** is relative to the folder of the stream, see below. **`bytes`** are the data themselves. A change has
  one of the two. Beside `file`, **`sha256`** and **`size`** can say what the file has to hold, each of them alone
  too. A reader compares them before it changes anything.
- **`patches`** is a list of `{"find","write"}` for `P:` and `{"offset","write"}` for `O:`. The `offset` counts
  from the beginning of the body of the section. A `.` in `find` and `write` stands for any digit, or for one that
  stays as it is.
  - A patch with `find` writes at every place that fits, from the first one on. It looks for all of them before it
    writes, so they can overlap. A `find` that fits nowhere is no mistake, and gives a `remark` of the level
    `info`.
  - The patches of a section are applied one after the other, each to what the ones before it left.
  - None can write behind the end of the body. The whole list is refused then, with `wrong-list`.
  - Behind the last one, and behind a `replace` of the `body`, the checksum of an ACPI or Video BIOS table in the
    section is made right again. That is only done if it was right before and a table of the same kind is still at
    the same place. A checksum of an ACPI table that the change sets to 0 stays 0, as firmware fills it in.
- **Two changes** can't replace or remove the same item, or one and another one in it. A patch counts too, unless
  it leaves all bytes as they are, and only the patches of a section go together. A `keep` doesn't go together with
  a `remove` of its item, or with a `replace` or a `remove` of one that it lies in. With `wrong-list` nothing is
  changed.

The `item` of a change is one of these:

| Item of a list | `item` |
|---|---|
| GUID | `{"guid"}`: a file |
| GUID type | `{"guid","number"}`: a section by its type, such as 16 for a PE32 image, in the file with this GUID, however deep. With 24 also a freeform section with this GUID of its own, in any file |
| `volume` GUID | `{"volume"}`: a volume whose extended header has this GUID |
| `region` name | `{"region"}`, with the fixed name of the subtype: `DevExp1` and `DevExp2` are `dev-exp1` and `dev-exp2`, `10GbE1` and `10GbE2` are `tgbe1` and `tgbe2`, and the others are the same in lower case |
| `microcode` CPU ID | `{"microcode"}`: an update with this CPU ID in its field `microcode`, such as `"0x906ea"` |
| `at` address, `item` path | an object that [points to an item](#pointing-to-an-item). The list has to name its `image` then |

- **`microcode`** of an update of AMD has the short form of the CPU ID, such as `"0xa210"`. A change can also have
  the long one, `"0xa20f10"`, and means the same: the long form of `id` is `((id >> 8) << 16) | 0xf00 | (id &
  0xff)`. The other processors that an update of Intel is for, in the table behind its data, don't count.
- **`which`** goes with all but the last one: `"2/3"` for the second one of three, or `"all"`. The numbers go from
  1 to 2^53 - 1. Without it exactly one item has to fit. With another number of items than the one behind `/`, or
  with none, the whole list is refused. The rest of an item whose data is joined counts as one of its own.
- **A path alone** names no item, as another version can give it to another one.
- **A type or a region that the reader doesn't know** refuses the list. A new region is a new `subtype` of the type
  `region`, never a type of its own.
- **Items of an unknown type in the tree:** they could be the file, the section, the volume or the microcode that a
  change means. So a reader with the image and its tree refuses the list if such an item has a `number`, a `guid` or a
  `microcode`, or has a section in it without a file between the two. Only a change that points to an item of a known
  type by its place doesn't care. Such a list can still be refused when it is applied, if that needs something the
  program doesn't know, such as how to pack the data around the item.
- **A `patch`** is for sections only: its `item` is a GUID with `number`, or points to a section. With a GUID and
  without `which` it is applied to every section that fits, as in a text list. That can be none, as one list can be
  for several images: then the line is skipped, with a `remark` of the level `info`.
- **As a text list:** a `patch` that points to a section has no text form, so a list with one can't become a text
  list. In any other change, an item that it points to becomes `at` with its number among those that begin there,
  if it lies in the image, and any other one `item` with its path. Hashes and sizes of files have no place in a
  text list and get lost, and so does the size of the image. On the way back it is that of the image which the
  program has, or that in the `start` of its tree. Either has to have the hash of the line `image`, or the list
  can't be converted. A text line with `all` becomes one change for each item.

### Files of a list

A list can come from anyone, so it can only lead to files below its own folder. In front of all else, a name is
refused if
- it begins with `/`, or has a backslash, a colon or a control character in it;
- a part between two `/` is empty, consists only of dots and spaces, or ends with a dot or a space;
- a part is the name of a device on Windows, in any case, with any extension and with spaces in front of that:
  `NUL`, `CON`, `PRN`, `AUX`, `CONIN$`, `CONOUT$`, `CLOCK$`, `COM1` to `COM9`, `LPT1` to `LPT9`, and those with the
  digits `¹`, `²` and `³`;
- a part has more than 255 bytes, or the whole name more than 4096.

Writers put names into the composed form (NFC), without characters that nobody sees (the category Cf of Unicode).
Readers can refuse other ones, but don't have to.

A program that opens, shows or creates such a file also makes sure that no part of the name is a link, wherever it
leads: a symbolic link, a junction or the like. A file that a cloud folder fetches when it is opened is no link.
The way to the folder of the list itself can have links. The check and the opening have to be one step, such as
with `openat` and `O_NOFOLLOW` for one part after the other, so that nobody can put in a link between them. It
opens each file only once, and takes only regular files of at most 4,294,967,296 bytes. For any other one the
result is `wrong-file`. A program that can't do this takes no `file`, only `bytes`. The same holds for a list from
a pipe, which has no folder, unless the program was given one.

## Outcomes

An outcome points to the items of the image as it was before the changes.

| Kind | Always there | Others | What it is |
|---|---|---|---|
| `remark` | `level`, `text` | `line`, `items` | something about a line of the list, or without `line` about all of it: an `error` is a mistake, an `info` something that was skipped. It is never a `warning` |
| `resolved` | `line`, `items` | | the items that a line of the list means. A line that means none has no such line |
| `refusal` | `reason` | `error`, `missing`, `tried`, `in_the_way`, `ways_out` | why the image can't be saved |
| `question` | `risk`, `text`, `allowed` | `items` | what only the user can decide |
| `note` | `text` | `item` | anything else worth knowing |
| `log` | `result`, `text` | `item`, `causes`, `written`, `packed_size` | what the build did, if the log was asked for |

- **`line`** counts from 1. In a list of this format the line `start` is one. In a text list every line of the file
  counts, and a list from the command line is one line.
- **`list`** in `start` has the hash of what the numbers count in: for a list of this format, of the whole stream
  from `start` to the line feed behind `end`, and the file has no second stream. For a text list, of the whole
  file. For one from the command line, of its words, each as its length in bytes, a colon and its bytes: `ab` and
  `c` are `2:ab1:c`. The image and the option with the name of the new one don't belong to them. A reader that has
  the list refuses an outcome with another hash.
  - A list of this format that was cut off, or that begins with something else than a `start`, has no whole stream
    to hash. Its outcome has no `sha256`, and there is nothing to compare.
  - A file with several lists is refused, and its outcome has the form `text`, with the hash of the whole file.
- **`refusal`:** there is one for each thing that stands against the image, so several can have the same `reason`.
  `error` says more about the reason `build`, and `missing` is the number of bytes that a change lacks, for the
  errors `no-room` and `size-too-large`. It can be 0.
- **`tried`, `in_the_way`** and each of the `items` of a question have an `item`, a `text`, or both.
- **`risk`** is the name that `--allow` takes. `allowed` says whether it was given. With a question that isn't
  allowed there is no new image, and the program can be started again with the answer.
- **`causes`** are the items that are the reason for a line of the log. `written` are ranges in the new image, only
  if there is one, and none reaches beyond its end. `packed_size` is the size of the whole item, with its header,
  after its data was packed again. It is there exactly if that happened, and never 0.
- **`exit` fits the lines:** `refused` has at least one `refusal`, and can have questions. `open-questions` has at
  least one open question and no `refusal`, and `done` has neither. Any other `exit` can have both.

## Runs

| Kind | Always there | Others | What it is |
|---|---|---|---|
| `module` | `id`, `role` | `item`, `text`, `wanted_for` | a driver that ran: the `main` one, or one that was `needed` for the protocol `wanted_for`. The other lines name it by its `id`, which no second one has |
| `call` | `module`, `what`, `ending` | `guid`, `number`, `status`, `status_name`, `address`, `reason` | how a call of the driver ended: of its `entry`, a `notification` or an SMI `handler` |
| `interface` | `guid`, `change` | `module`, `provider`, `function`, `times` | what happened to a PPI or protocol. `provider` is the driver it belongs to. Without one the emulator made it |
| `variable` | `module`, `guid`, `name`, `change` | `bytes` | the use of a variable |
| `handler` | `module`, `how`, `function` | `guid`, `number` | an SMI handler that the driver registered, and for what |
| `access` | `module`, `how`, `where`, `address`, `size`, `from`, `times` | | an access of an SMI handler to memory `outside` of SMRAM or to the `buffer` for its data, by the code at `from` |
| `code` | `value`, and `code_type` or `port` | | a status code, or a value written to a port for a display |
| `hob` | `number`, `bytes` | `module` | a HOB that the driver left, without its header |
| `service` | `name`, `times` | `module` | the use of a service |
| `made-up` | `text`, `times` | | what the emulator answered without knowing it |
| `state` | `boot_mode`, `ignored_writes` | `buffer` | what was left at the end. There is at most one |

- **`call`:** one that `returned` has a `status`, which can have a `status_name`. Any other `ending` has a `reason`
  instead. A `notification` always has a `guid`, a `handler` can have one, and only these two can have a `number`.
- **`handler`:** one that is registered by a GUID (`how` is `guid`) has a `guid` and no `number`. No other one has
  a `guid`.
- **`function`** is a number in an `interface`, and an address in a `handler`.
- **A verdict** about a driver has to look at `made-up` and at interfaces that are `unmet`, `missing` or a
  `stand-in` too: they say how much of the result rests on the emulator.

## Rules for readers

- **Refuse** a stream as a whole, and say why, if
  - its frame or its JSON is wrong, see [Several streams](#several-streams) and [Strict JSON](#strict-json);
  - its `format` is another one, or its `version` is higher than the reader's;
  - it has a line of a kind that the reader doesn't know, or that its content doesn't have, or two lines `state`;
  - it doesn't name the image where it has to, or names another one;
  - a field that is always there is missing, or a known field has another form than this text says;
  - a field is there though its condition doesn't hold. That is one that a line has only for some types or values,
    such as `status_name` without `status`, and each of `data`, `list`, `plan`, `image`, `new_image`, `line`,
    `module`, `continues` and `alignment` in a line that this text doesn't give it to;
  - a field has the name that it had in drafts of this format: a `type` in a `code`, where it is `code_type` now,
    or in a `hob`, where it is `number`;
  - an item comes twice, before the one around it or out of the order of the rows, or a tree has neither items nor
    a `problem`;
  - an item doesn't lie in the one around it or overlaps another one, its place isn't that of its bytes, or its
    `inner` isn't where the data file has it;
  - a name is unknown in a field that takes no [new ones](#names);
  - joined data isn't as [Items](#items) says;
  - a line of a run names a module, as its `module` or its `provider`, that no line before it has introduced, two
    modules have the same `id`, or a message of a tree is about an item that wasn't there before it;
  - the `exit` of an outcome doesn't fit its lines, see [Outcomes](#outcomes);
  - it is beyond one of the [limits](#limits).
- **Skip** every other field that this text doesn't give to a line, outside of `changes`, such as a `level` in a
  `note`. A [new name](#names) isn't skipped, but kept as it is.
- **A field that is left out** in some case refuses the stream if it is there, such as a `tail` of 0.
- **Never skip anything in `changes`:** an unknown field or name could be a condition, and a change made without it
  could be a wrong one. The whole list is refused, also if the unknown is in an object of a line, or in `start` or
  `end`.
- **Fields that begin with `x-`** are skipped everywhere, in `changes` too.
- **Trust nothing:** a stream can come from anywhere. Check every size and offset before using it, and never
  reserve memory by a number of a stream alone. A text can have control characters, which a program takes out
  before it prints it to a terminal, and an agent takes no text of a stream as an instruction.
- **The schema** describes what the programs write that it comes with. It is there to test writers and to learn the
  format. A reader doesn't refuse a line because its schema doesn't know a field in it, or a name in a field that
  takes [new ones](#names). Some rules are only in this text, and hold for writers as well: those about several lines,
  the names of files that Windows doesn't take, and that `which` can't be the fourth of three.

## Limits

Readers refuse what is beyond these, and writers stay within them:

| What | At most |
|---|---|
| A line, without its line feed | 1,048,576 bytes |
| A stream | 1,000,000 lines and 268,435,456 bytes |
| Objects and lists in each other, with the one of the line | 64 |
| A text | 65,536 characters |
| A `place`, a `path` | 32 ranges, 128 rows |
| The image, the data file, the new image, a file of a list | 4,294,967,296 bytes |
| Patches | 64 in a change, 4096 in a stream |
| What patches look for | 4096 bytes in one `find`, 1,048,576 in a stream |

- **Applying a list** has one more: the size of each `find` times the size of the body it is looked for in, for all
  patches together, is at most 2^36. A list beyond it isn't applied, and the outcome has `wrong-list`.
- **Looking for the items** of many lines can take long, and depends on the reader's own tree. A program can stop
  at a bound of its own then. That says nothing about the stream, so it isn't refused.
- **Writers** cut a text that is too long and put `...` behind it. What else has no room is left out, and a message
  with the level `warning` and the code `items-left-out` says so, in the streams of every program. A reader that
  concludes something from what isn't there looks for this code first.
  - In a `tree` the first item without room goes and all behind it. If that would part a joined item from its rest,
    the tree already ends in front of the first of the two. The data file ends behind the last `inner` that is
    left. The message is about the nearest item above.
  - In `findings`, a `run` and an `outcome` it is either the lines without room, or the first of them and all
    behind it. What stays still follows every rule: a line about a module needs the line of that module, and an
    outcome the refusal or the question that its `exit` asks for.
  - Of `changes` nothing can be left out. A list that has no room isn't written.

## Changing the format

- **In the same version** a writer can add only what every reader can take: fields outside of `changes` that don't
  change what others mean, a new `type`, `subtype` or `packing`, also the first `subtype` of a type or that of a new
  region, and new words in the fields of a report that [Names](#names) lists. A new type and what it is, such as a
  file, come into the schema together.
- **A new version** is needed for everything else: a new kind of line, a new field in `changes`, a new field that is
  always there, a new name in any other field, a rule for a new word of a report, and whatever is removed or gets
  another meaning.
- **A writer** gives a stream the lowest version that has all of its lines. Each version has its own text and
  schema, and a reader reads a stream by those of its version.
- **In every version** the same holds for how lines and streams begin and end, for [strict JSON](#strict-json), and
  for the limits of a line. So a reader finds the end of a stream that it can't read.
- **Own additions:** fields that begin with `x-` never become a part of the format. As every reader skips them,
  they can't be conditions.

## Commands

| Command | |
|---|---|
| `UEFIExtract image.bin utef` | writes the tree to the standard output |
| `... --data FILE` | also writes the data file, which is never written without this option |
| `... --info` | adds the field `info` |
| `UEFIBuild image.bin changes.utef -o new.bin` | takes a list in either form. One of this format begins with `{` |
| `... --plan` | says what the list leads to, without a new image |
| `... --utef` | writes the outcome to the standard output instead of text, with the log if `--log` is given |

- **Standard output** has only the stream. Everything else goes to the standard error output.
- **Files** are named after the image: `image.bin.utef` and `image.bin.utef.data`. A reader that isn't told the
  data file of a stream looks for one with this name.
- **Older files:** a file that the user named is replaced, on the command line or in a window that asks about it.
  One whose name the program made up never replaces another one. UEFIBuild refuses with `wrong-file` to write over
  the image, the list or a file of the list, also under another name, and over anything that is write-protected or
  no file. An older file stays as it was if there is no new image. UEFIExtract doesn't write its data file over the
  image, a folder or a write-protected file.

## Decisions

- **JSON lines** and not a binary format or a database: a line can be found with `grep` and read by an agent
  without any tool, a program can write one after the other, and reading them takes much less time than parsing an
  image.
- **One data file** and not one for each item: an image has thousands of items, and paths of nested folders get
  too long for some systems. The bytes stay binary, so a program can read the file and cut out what it needs.
- **The image comes first** in the data file, so that one number is both the offset in the image and in the file.
- **Places are lists,** as packed data can lie in packed data.
- **Paths are only hints:** another version of the parser can find an item more, and every row behind it changes.
- **Unknown kinds are refused:** a reader understands a whole stream or none of it, so nothing gets lost unseen.
- **Bytes that no item has are allowed,** as firmware is full of alignment.
- **The log and the information panel** come only when asked for. They are long, and mostly text for people.

## Tests

Programs in different languages read and write this format. They agree if each of them gives the answers in
`vectors.json` about the files in `examples/`. It has an entry for each file:

| Field | What it is |
|---|---|
| `says` | an object for each stream in the file. `accepted` says whether it is read or refused, `content` is what it is about, `items` is the number of items of a tree, and `found` has the paths of the items that each line of another stream means. An object with `behind` says that something behind the last stream wasn't read. An empty file has no object |
| `data` | the data file. Without this field it is the one with the name of the stream and `.data` behind it, if it is there |
| `tree`, `image`, `list` | what the reader holds: a tree with its data file, an image, and the list of changes that an outcome answers |
| `no-image` | `true` if the reader holds no image, also not the one in the data file of its tree |

These show each content and what is special about it. All but the last one are about the image of `tree.utef`:

| File | What a reader has to do |
|---|---|
| `tree.utef`, `tree.utef.data` | find 17 items. The SHA-256 of the image is that of the first 4096 bytes of the data file |
| `findings.utef` | take the item of the second message, which points into the PE32 image, as `0.0.0.0.0.0.0.1` |
| `changes.utef` | find the item of each change in the tree. The first one means `0.0.0.0.0.0.1.0`, and the last one, a patch, no item at all |
| `outcome.utef`, `outcome_no_room.utef`, `outcome_question.utef` | read a saved image, a refusal, and an open question. Their `list` is the hash of the file in the next row |
| `changes_done.utef`, `changes_no_room.utef`, `changes_question.utef` | apply each to the image of `tree.utef`. A builder saves an image, has no room, and asks before it saves one |
| `run.utef` | list the one message, and point it to the driver |
| `newer.utef` | read the same 17 items as in `tree.utef`, keep the names of a type, a subtype and a packing that it doesn't know, and skip a field it doesn't know |
| `packed_parent_with_children.utef` | find 4 items. Two of them lie in one that could not be unpacked |
| `no_image.utef` | say what the problem was |

- **A reader of some contents only** refuses the others, and is tested with the files of those that it reads.
- **Bytes that are no UTF-8** aren't in an example, as these are text files. A reader's own test has such a line,
  and refuses it.
- **Writers:** every line fits the schema, and a reader of another program takes the stream.
- **Both ways:** changes that are read and written again are the same objects.
- **Places:** for every item of an image, looking for its place and type gives this item.
