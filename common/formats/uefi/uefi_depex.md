# Dependency expressions

The condition a PEI, DXE or MM driver waits for before the dispatcher starts it: which PPIs or protocols must be
installed, combined with AND, OR and NOT, or that it runs right before or after another driver. The expression
is a program for a stack machine, one opcode after the other.

- **Code:** `uefi_depex.h` has the opcodes and the message numbers, `uefi_depex.cpp` the parser,
  `uefi_depex_tests.cpp` the tests.
- **Items:** none of its own. The dependency section gets the expression in its info.

## Where it is

In a section of a driver's file: a DXE dependency section (13h), a PEI dependency section (1Bh) or an MM
dependency section (1Ch).

## Example

```
Name                      Type       Subtype           Text
DXE dependency section    Section    DXE dependency
```

Its info, after the fields of the section:

```
Parsed expression:
PUSH 13A3F0F6-264A-3EF0-F2E0-DEC512342F34
PUSH E857CAF6-C046-45DC-BE3F-EE0765FBA887
AND
END
```

A GUID the GUID database knows is shown by its name instead.

## Layout

Each opcode is one byte; three are followed by the GUID of a driver or a PPI or protocol.

| Opcode | Name | What follows | What it does |
|--------|------|--------------|--------------|
| 00h | BEFORE | a driver's GUID | the driver runs right before that one; first and only opcode |
| 01h | AFTER | a driver's GUID | the driver runs right after that one; first and only opcode |
| 02h | PUSH | a GUID | true when that PPI or protocol is installed |
| 03h | AND | | |
| 04h | OR | | |
| 05h | NOT | | |
| 06h | TRUE | | |
| 07h | FALSE | | |
| 08h | END | | the last opcode |
| 09h | SOR | | schedule on request; first opcode, the rest follows it |

## How it is found

By the type of the section. An MM dependency section of older Intel drivers holds the string packs of the
Framework's HII instead, which [their parser](../intel/intel_string_packs.md) recognizes first.

## What is verified

- BEFORE and AFTER are the only opcode before END, and the section has room for exactly that.
- SOR comes first, and something follows it.
- BEFORE, AFTER and SOR don't come later in the expression.
- A PUSH has its whole GUID.
- END is there, and it is the last opcode.
- The expression works out to one value: every operator finds its values, and nothing is left over.

## Messages

| Number | Level | Message | Meaning |
|--------|-------|---------|---------|
| DEPEX-001 | error | DEPEX section too short | Less than two bytes, the shortest expression being TRUE and END |
| DEPEX-002 | error | DEPEX section that starts with BEFORE opcode has a wrong size | Such a section has 12h bytes |
| DEPEX-003 | error | DEPEX section ends with non-END opcode | After BEFORE and its GUID |
| DEPEX-004 | error | DEPEX section that starts with AFTER opcode has a wrong size | Such a section has 12h bytes |
| DEPEX-005 | error | DEPEX section ends with non-END opcode | After AFTER and its GUID |
| DEPEX-006 | error | DEPEX section too short for a section starting with SOR opcode | |
| DEPEX-007 | error | DEPEX section with a misplaced BEFORE opcode | |
| DEPEX-008 | error | DEPEX section with a misplaced AFTER opcode | |
| DEPEX-009 | error | DEPEX section with a misplaced SOR opcode | |
| DEPEX-010 | error | The rest of DEPEX section too short for PUSH opcode | |
| DEPEX-011 | error | DEPEX section has opcodes after END opcode | |
| DEPEX-012 | warning | DEPEX section with unknown opcode ... | The parse stops there |
| DEPEX-013 | warning | DEPEX expression leaves ... values, only the last one counts | AND or OR is missing between them, so the driver doesn't wait for the others |
| DEPEX-014 | error | DEPEX expression has an operator without its values, so it is always false | AND and OR take two values, NOT takes one |
| DEPEX-015 | error | DEPEX section without END opcode | Such an expression is always false |

## Decisions

- **The expression is shown only when all of it is read.** After a message that ends the parse the section's info
  has no expression, because a part of one would read as the whole condition.
- **An expression that is whole but wrong is shown** with its message: what is left over or missing can be read in
  it.
- **An unknown opcode is a warning,** not an error: it can be one of a later specification.
- **A long list ends with "and N more".** A list shows at most `MAX_ROWS_OF_LIST` rows, and all lists of an image share
  `MAX_LISTED_ROWS`, because crafted data can hold thousands of long lists.

## Not done yet

Nothing.

## Not known

Nothing.

## For the image builder

Nothing in the expression depends on the place of the section.
