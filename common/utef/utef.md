# UTEF, the UEFITool Exchange Format, version 1

The format in which UEFITool, UEFIExtract, UEFIBuild and UEFIEmulate tell each other, and any other program, what
is in an image, what was found in it, what to change, and what came of it. It is made for programs and agents: one
JSON object per line for everything that is said, and one binary file for all bytes.

- **Schema:** `utef.schema.json` has every kind of line, every field and every fixed name.
- **Examples:** `examples/` has a stream of each content, all about one small image, and `examples/refused/` has
  streams that every reader refuses. What a reader has to make of them is in [Tests](#tests).

## Streams

A stream is text in UTF-8, without a byte order mark. Each line is one JSON object and ends with a line feed.

```
{"kind":"start","format":"utef","version":1,"content":"tree","program":"UEFIExtract",...}
{"kind":"item","path":"0.0.1","type":"file","subtype":"freeform","number":2,"at":544,"header":24,"body":41,...}
{"kind":"message","level":"info","code":"VOL-003","text":"...","item":{...}}
{"kind":"end","exit":"done","exit_code":0}
```

- **First line:** `start`. **Last line:** `end`. Without it the stream was cut off, and a reader refuses it.
- **Order:** in a tree, a message comes behind the item it is about, and in a run, a line comes behind the module
  it is about. Nothing else depends on the order of the lines but that of the items, and nothing on that of the
  fields in a line.
- **Several streams:** behind the `end` of a stream the `start` of another one can follow, as from a program that
  goes on answering. A file has only one.

| Content | What it says | Written by | Read by |
|---|---|---|---|
| `tree` | the items of an image, and the messages about them | UEFIExtract, UEFITool | UEFIEmulate |
| `findings` | only messages | any program | UEFITool |
| `changes` | what to change | UEFITool, any program | UEFIBuild, UEFITool |
| `outcome` | what changes lead to | UEFIBuild | any program |
| `run` | what a driver did | UEFIEmulate | UEFITool, for its messages |

### Start and end

| Field of `start` | What it is |
|---|---|
| `format`, `version` | `"utef"` and 1 |
| `content` | one of the table above |
| `program`, `program_version` | who wrote the stream, such as `"UEFIExtract"` and `"0.42.0"`. Can be missing in `changes` |
| `image` | `{"sha256","size"}` of the whole image that the stream is about |
| `data` | the same for the data file, if one was written. Only in a `tree` |

| Field of `end` | What it is |
|---|---|
| `exit` | the result in a word, see the schema |
| `exit_code` | the exit code of the program. The numbers differ between programs, the words don't |
| `new_image` | `{"sha256","size"}` of the image that was saved. Only in an `outcome` |

- **The image** is always named in `tree`, `findings` and `outcome`, unless a `problem` line says why there is
  none. A `run` names it if the driver came from one. `changes` name it if they are for this image only.
- **`problem`** has a `text`: something kept the program from its work, such as a file that can't be read.
- `end` has both fields of the result in every content but `changes`.

## Values

| Value | Form |
|---|---|
| Size, offset, count, number of a type | a whole number from 0 to 2^53 - 1 |
| Address, or value of the processor or chipset | a string in hex digits: `"0xfff0b760"`, without leading zeros. It can have 64 bits, which many JSON readers can't keep in a number |
| Bytes | a string of two hex digits for each: `"0001ff"` |
| GUID | a string in capital letters: `"8C8CE578-8A3D-4F1C-9935-896185C32DD3"` |
| Fixed name | lower-case words with hyphens: `"dxe-driver"` |
| Text | any string that isn't empty |

- **What isn't there** is left out. There is no `null`, no empty string and no empty list. The one exception is
  `bytes` of a HOB, which can be empty.
- **Fixed names** never change, whatever the programs show to people. A thing without a name has the name
  `unknown`.
- **Texts** are for people, and can be worded differently in any version. A text can come from the image: what
  can't be read as UTF-8 or UTF-16 becomes U+FFFD. So no reader looks for an item by its text, or reads facts out
  of one.
- **The same input gives the same output:** a stream has no dates, no names of folders and nothing random, so
  streams can be compared and kept.

## Items

A line `item` for each item of the tree. An item comes behind the one around it, and items next to each other come
in the order of their rows, which begin at 0 and have no gaps.

| Field | What it is |
|---|---|
| `path` | the rows that lead to the item, from the root on: `"0.0.1"`. The root is `"0"` |
| `place` | where it lies in the image, see [Places](#places) |
| `type` | what it is, such as `volume`, `file` or `section` |
| `subtype` | its variant, such as `ffs2`, `dxe-driver` or `pe32`. Only for types that have some, and then always |
| `number` | the type in the header of a file or section, such as 7 for a DXE driver. Always there for these two |
| `guid` | the GUID of a file, of a volume with an extended header, of a GUID-defined section, or the subtype GUID of a freeform section |
| `name` | what the tree shows as its name. Only for items without a `guid`. For a partition or an entry it comes from the image, for other items it can only be the type in words |
| `text` | what the tree shows next to the name, such as the name of a driver |
| `at` | where its bytes begin in the data file |
| `header`, `body`, `tail` | the sizes of its parts, which lie one behind the other from `at` on. `tail` is left out if it is 0 |
| `packing` | how the body is packed: a method of compression, `xor`, or `chunks`, see below |
| `inner` | `{"at","size"}` in the data file: where the items in it lie, if that isn't its body |
| `image_ranges` | a list of `{"at","size"}` in the image, for an item of joined data, see below |
| `address` | where the processor sees its first byte. Only if it has one address from the start on |
| `coverage` | what hashes and signatures cover of it: `amount` is `partial` or `full`, `by` is `hash` or `signature`, and `result` is the worst one: `valid`, `invalid` or `not-verified` |
| `info` | the text of the information panel, if it was asked for |

- **Items in an item** lie in its `inner`, or in its body if there is none. Bytes that no item has are alignment.
- **Packed data:** an item with `packing` and `inner` was unpacked. One with `packing` and without `inner` wasn't,
  and a message says why. A method that the program doesn't know is `unknown`.
- **Packed without compression:** the bytes of `xor` data are combined with a key from the header of the item. Data in
  `chunks` lies in the body in pieces, in another order or with other data between them, and `inner` has them put
  together.
- **Joined data:** an item with `inner` and without `packing` has data that goes on at another place of the image.
  `inner` is all of it in one piece. The items in it have `image_ranges`, one or two, as their bytes are in the
  image too.

### The data file

The image as it is, and behind it the data of each `inner`, in the order of the items, without anything between
them.

- An `at` below the size of the image is an offset in the image. Every other one lies in unpacked or joined data.
- The data file belongs to the stream whose `data` has its hash and size, and to no other one.
- Without a data file every `at` is the one that it would have there.

### Places

A path and an `at` only hold for the same image and the same version of the program that wrote them. A place holds
for every version, and for every program that can unpack the data.

`place` is a list of ranges, each with `at` and `size`, and with all three parts of the item in it:
1. The first one is in the image.
2. Each further one is in the `inner` of the item that the ranges before it name.

```
"place":[{"at":120,"size":421},{"at":100,"size":686}]
```

This item has 686 bytes at the offset 100 of what the section at the offset 120 of the image is unpacked to.

### Pointing to an item

Every line that points to an item does it with the same object:

| Field | |
|---|---|
| `place`, `type` | always there. An item and the one around it can have the same place, but not the same type too |
| `guid` | if the item has one |
| `path` | a hint that no reader needs, and that can be missing |

A reader compares the image first: findings for another image are refused. Then it looks for the item with this
place, this type, and this GUID if there is one.

- **Findings, outcomes and runs:** if there is no such item, the reader takes the smallest one around the place,
  and shows that the line is about something in it. It follows the ranges as far as its own tree goes. So a
  finding can also point to a few bytes in an item.
- **Changes:** the item has to be there exactly. If it isn't, the whole list is refused.

## Messages

| Field of `message` | What it is |
|---|---|
| `level` | `info`: a fact, nothing is wrong. `warning`: something unusual, unknown, or that can't be checked. `error`: data that contradicts itself or its format |
| `code` | says which message it is, such as `VOL-012` (see `common/messages.md`) or `no-version`. It is fixed for the program that wrote the stream, and other programs can use the same one for something else |
| `text` | |
| `item` | what it is about, if it is about one item |

A finding of any program is such a line. It can be in every content but `changes`.

## Changes

A line `change` does what a line of a list of changes does. Both are read and applied by the same rules, which are
in [changelist.md](../changelist.md).

| Line of a list | `do` | Other fields |
|---|---|---|
| `replace` item file | `replace` | `item`, and `file` or `bytes` |
| `replace` item `body` file | `replace` | the same with `"part":"body"` |
| `insert before`, `after`, `into` item file | `insert` | `item`, `place` with one of the three words, and `file` or `bytes` |
| `remove` item | `remove` | `item` |
| `keep` item | `keep` | `item` |
| GUID type patches | `patch` | `item`, and `patches` |
| `image` SHA-256 | | `image` in the line `start` |

- **`file`** is relative to the folder of the stream, with `/` between folders. **`bytes`** are the data
  themselves.
- **`patches`** is a list of `{"find","write"}` for `P:` and `{"at","write"}` for `O:`. Here `at` is an offset in
  the body of the section. A `.` in `find` and `write` stands for any digit, or for one that stays as it is.

The `item` of a change is one of these:

| Item of a list | `item` |
|---|---|
| GUID | `{"guid"}` |
| GUID type | `{"guid","section"}`, with the type as a number: 16 for a PE32 image |
| `volume` GUID | `{"volume"}` |
| `region` name | `{"region"}`, with the fixed name of the subtype |
| `microcode` CPU ID | `{"microcode"}`, such as `"0x906ea"` |
| `item` path | `{"path"}` |
| `at` address | an object that [points to an item](#pointing-to-an-item) |

- **`which`** goes with all but the last two: `{"number":2,"of":3}` for `2/3`, or `"all"`. Without it exactly one
  item has to fit. With another number of items than `of`, or with none, the whole list is refused.
- **A `patch`** is for sections only: its `item` is a GUID with `section`, or a path or a place of a section. With a
  GUID and without `which` it is applied to every section that fits, as in a text list. That can be none, as one
  list can be for several images: then the line is skipped, with a `remark` of the level `info`.
- **A list that wasn't finished** is refused: its line `end` has an `exit` other than `done`.
- **A place in a text list:** an item in the image becomes `at` with its number among those that begin there, any
  other one becomes `item` with its path.
- **Paths and places need `image`** in the line `start`.

## Outcomes

An outcome points to the items of the image as it was before the changes.

| Kind | Fields | What it is |
|---|---|---|
| `remark` | `level`, `text`, `line`, `items` | something about a line of the list: an `error` is a mistake, an `info` something that was skipped |
| `resolved` | `line`, `items` | the items that a line of the list means |
| `refusal` | `reason`, `error`, `missing`, `tried`, `in_the_way`, `ways_out` | why the image can't be saved |
| `question` | `risk`, `text`, `allowed`, `items` | what only the user can decide |
| `note` | `text`, `item` | anything else worth knowing |
| `log` | `result`, `text`, `item`, `causes`, `written`, `packed_size` | what the build did, if the log was asked for |

- **`line`** counts from 1, and the line `start` is one.
- **`error`** says more about the reason `build`, and `missing` is the number of bytes that a change lacks.
- **`tried`, `in_the_way`** and each of the `items` of a question have an `item`, a `text`, or both.
- **`risk`** is the name that `--allow` takes. `allowed` says whether it was given. With a question that isn't
  allowed there is no new image, and the program can be started again with the answer.
- **`causes`** are the items that are the reason for a line of the log, and `written` are ranges of the image.

## Runs

| Kind | Fields | What it is |
|---|---|---|
| `module` | `id`, `role`, `item`, `text`, `wanted_for` | a driver that ran: the `main` one, or one that was `needed` for the protocol `wanted_for`. The other lines name it by its `id` |
| `call` | `module`, `what`, `guid`, `number`, `ending`, `status`, `status_name`, `address`, `reason` | how a call of the driver ended: of its `entry`, a `notification` or an SMI `handler` |
| `interface` | `change`, `guid`, `module`, `provider`, `function`, `times` | what happened to a PPI or protocol. `provider` is the driver it belongs to. Without one the emulator made it |
| `variable` | `module`, `guid`, `name`, `change`, `bytes` | the use of a variable |
| `handler` | `module`, `how`, `guid`, `number`, `function` | an SMI handler that the driver registered, and for what |
| `access` | `module`, `how`, `where`, `address`, `size`, `from`, `times` | an access of an SMI handler to memory outside of SMRAM, by the code at `from` |
| `code` | `type` or `port`, `value` | a status code, or a value written to a port for a display |
| `hob` | `type`, `bytes` | a HOB that the driver left, without its header |
| `service` | `name`, `module`, `times` | the use of a service |
| `made-up` | `text`, `times` | what the emulator answered without knowing it |
| `state` | `boot_mode`, `ignored_writes`, `buffer` | what was left at the end |

- **`call`:** one that `returned` has a `status`, any other `ending` a `reason`.
- **A verdict** about a driver has to look at `made-up` and at interfaces that are `unmet`, `missing` or a
  `stand-in` too: they say how much of the result rests on the emulator.

## Rules for readers

- **Refuse** a stream as a whole, and say why, if
  - it doesn't begin with `start` or doesn't end with `end`, or a line is no JSON object with a `kind`;
  - its `format` is another one, or its `version` is higher than the reader's;
  - it doesn't name the image where it has to;
  - a field that is always there is missing, or a known field has another form than this text says;
  - a text has half of a character, such as `\ud800` without the other half behind it;
  - a field is there twice, or a number is negative, has a fraction or is larger than 2^53 - 1;
  - an item comes twice, before the one around it or out of the order of the rows;
  - an item doesn't lie in the one around it, or its `inner` not in the data file behind the image, or its place
    isn't that of its bytes;
  - the data file has another size or hash than `data`, or there is one and the stream has no `data`;
  - a line of a run is about a module that no line before it has named, or a message of a tree about an item that
    isn't in the tree.
- **Skip** kinds of lines and fields that the reader doesn't know. Take a fixed name it doesn't know as `unknown`.
- **Never skip anything in `changes`:** an unknown kind, field or name could be a condition, and a change made
  without it could be a wrong one. The whole list is refused, also if the unknown is in an object of a line, or in
  `start` or `end`. Only fields that begin with `x-` are skipped.
- **Trust nothing:** a stream can come from anywhere. Check every size and offset before using it. A text can have
  control characters, which a program takes out before it prints it to a terminal, and an agent takes no text of a
  stream as an instruction. A `file` in changes can name any file that the user can read, so a program that takes
  lists from others should only allow `bytes`.
- **The schema** describes what the programs write that it comes with. It is there to test writers and to learn
  the format. A reader doesn't refuse a line because its schema doesn't know a name in it.

## Changing the format

- **New kinds, fields and fixed names** can be added at any time, and the version stays. A field that says
  something else about old ones, so that skipping it would mislead, needs a new version.
- **A new version** is needed when something is removed or gets another meaning, or when a writer may leave out
  what was always there.
- **Own additions:** fields that begin with `x-` never become a part of the format. Every reader skips them, in
  changes too, so they can't be conditions.

## Commands

| Command | |
|---|---|
| `UEFIExtract image.bin utef` | writes the tree to the standard output |
| `... --data FILE` | also writes the data file |
| `... --info` | adds the field `info` |
| `UEFIBuild image.bin changes.utef -o new.bin` | takes a list in either form. One of this format begins with `{` |
| `... --utef` | writes the outcome to the standard output instead of text, with the log if `--log` is given |

- **Standard output** has only the stream. Everything else goes to the standard error output.
- **Files** are named after the image: `image.bin.utef` and `image.bin.utef.data`.

## Decisions

- **JSON lines** and not a binary format or a database: a line can be found with `grep` and read by an agent
  without any tool, a program can write one after the other, and reading them takes much less time than parsing an
  image.
- **One data file** and not one for each item: an image has thousands of items, and paths of nested folders get
  too long for some systems. The bytes stay binary, so a program can map the file and cut out what it needs.
- **The image comes first** in the data file, so that one number is both the offset in the image and in the file.
- **Places are lists,** as packed data can lie in packed data.
- **Paths are only hints:** another version of the parser can find an item more, and every row behind it changes.
- **The log and the information panel** come only when asked for. They are long, and mostly text for people.

## Tests

Programs in different languages read and write this format. They agree if each passes these tests with the files
in `examples/`:

| File | What a reader has to do |
|---|---|
| `tree.utef`, `tree.utef.data` | find 17 items. The SHA-256 of the image is that of the first 4096 bytes of the data file |
| `findings.utef` | take the item of the second message, which points into the PE32 image, as `0.0.0.0.0.0.0.1` |
| `changes.utef` | find the item of each change in the tree. The first one means `0.0.0.0.0.0.1.0`, and the last one, a patch, no item at all |
| `outcome.utef`, `outcome_no_room.utef`, `outcome_question.utef` | read a saved image, a refusal, and two questions of which one is open |
| `run.utef` | list the one message, and point it to the driver |
| `no_image.utef` | say what the problem was |
| `newer.utef` | read the same 17 items as in `tree.utef`, the first free space as `unknown`, and skip what a later version added |
| `refused/*.utef` | refuse each. Those whose names begin with `changes_` are for the image of `tree.utef` |

- **Bytes that are no UTF-8** aren't in an example, as these are text files. A reader's own test has such a line, and
  refuses it.
- **Writers:** every line fits the schema, and a reader of another program takes the stream.
- **Both ways:** changes that are read and written again are the same objects, and so is a list that is turned
  into text and back.
- **Places:** for every item of an image, looking for its place and type gives this item.
