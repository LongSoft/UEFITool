# AMI sign-on

AMI's setup shows two messages when the machine starts: AMI's copyright with the version of the setup, and a line of
the vendor's, often with the date and version of the BIOS. This structure holds both.

- **Code:** `ami_sign_on.h` has the structure, `ami_sign_on.cpp` the parser, `ami_sign_on_tests.cpp` the tests.
- **Items:** one for the sign-on, and a padding for anything else in its section.

| Item type | Subtype | Shown as |
|-----------|---------|----------|
| `AmiSignOn` | | AMI sign-on |

## Where it is

In a Freeform subtype GUID section of GUID 2EBE0275-6458-4AF9-91ED-D3F4EDB100AA, in the file
A59A0056-3341-44B5-9C9C-6D76F7673817. Some images use the GUID FB1B5133-B3B2-4F14-9675-BEF833BB1440 for the section
instead. AMI gives sections of other data the first GUID too, such as the one with the [firmware ID](ami_firmware_id.md),
so the signature tells the sign-on apart.

## Example

```
Name          Type          Text
AMI sign-on   AMI sign-on

Version: 2
First message: Version %x.%02x.%04x. Copyright (C) 2012 American Megatrends, Inc.
Second message: BIOS Date: 11/02/2017 17:27:31 Ver: 0ACJA
Logo formats: 00000003h (BMP, JPEG)
Largest logo: 800x600
```

## Layout

| Offset | Size | What |
|--------|------|------|
| 0 | 5 | signature `$SGN$` |
| 5 | 1 | version, 2 |
| 6 | 2 | reserved, 0 |
| 8 | | the first message, with a zero at its end |
| | | the second message, with a zero at its end |
| | 14 | `AMI_SIGN_ON_LOGO`, in most sign-ons: signature `$LGO$`, version 1, the formats and the size of the logo |

- **The first message:** where the message has placeholders such as `%x`, the setup puts its own version and the year
  the BIOS was built. The info shows the message as it is stored.
- **The second message:** the vendor's text, which the setup shows as it is, or not at all when the vendor hides it.
- **An empty message:** a vendor can leave either message empty. The info then shows `empty`.
- **The logo:** which formats the vendor's logo can have, and how high and wide it can be. A size of 0 is shown as not set.
  Zeros can lie in front of this structure. It is the tail of the item.

## How it is found

By the GUID of its section. Only a sign-on with the signature, version 2, and a zero behind each message is shown as
one; any other data in the section is parsed as before.

## What is verified

Nothing. The structure has no checksum.

## Messages

None.

## Decisions

- **Padding behind it** moves with the sign-on, so it doesn't fix the section in place.
- **Only version 2:** the setup shows no sign-on of an older version, and no image has a newer one.

## Not known

- What a structure that begins with `$NGS$` instead of `$SGN$` means, with the same fields otherwise. The setup doesn't
  show it, and it stays a plain section.
