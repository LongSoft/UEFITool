# UEFITool

UEFITool is a viewer and editor of firmware images conforming to UEFI Platform Interface (PI) Specifications.

![UEFITool icon](https://raw.githubusercontent.com/LongSoft/UEFITool/main/UEFITool/icons/uefitool_64x64.png "UEFITool icon")  
[![CI Status](https://github.com/LongSoft/UEFITool/actions/workflows/main.yml/badge.svg?branch=main)](https://github.com/LongSoft/UEFITool/actions)


## Very Brief Introduction to UEFI

Unified Extensible Firmware Interface or UEFI is a post-BIOS firmware specification originally written by Intel for Itanium architecture and then adapted for X86 systems.  
The first EFI-compatible x86 firmwares were used on Apple Macintosh systems in 2006, PC motherboard vendors started putting UEFI-compatible firmwares on their boards in 2011.  
Today there are numerous systems using UEFI-compatible firmware including PCs, Intel-based Macs, Tablets and Smartphones on x86, x86-64, arm64 and RISC-V architectures.  
More information on UEFI is available on [UEFI Forum official site](https://uefi.org/faq) and in [Wikipedia](https://en.wikipedia.org/wiki/Unified_Extensible_Firmware_Interface).  
  
## Very Brief Introduction to UEFITool

UEFITool is a cross-platform open source application written in C++/Qt that parses UEFI-compatible firmware images into a tree structure, verifies their integrity and provides a GUI to manipulate their elements.
Project development started in the middle of 2013 because of the lack of cross-platform open source utilities for tinkering with UEFI images.  

In the beginning of 2015 the major refactoring round was started to make the program compatible with newer UEFI features including FFSv3 volumes and fixed image elements. 
The result is in versions A1 to A78, and in 0.40.0 and newer.

## Programs

* **UEFITool** shows an image as a tree in a window, checks it, and changes it.
* **UEFIExtract** parses an image on the command line, extracts its items and finds patterns in them. It never changes the image.
* **UEFIBuild** changes an image on the command line. It takes the place of UEFIPatch and UEFIReplace of versions up to 0.28.

All three use the same engine. Jethro Beekman's [tree](https://github.com/jethrogb/uefireverse) utility can be used to work with the tree that UEFIExtract extracts. The search of UEFIExtract was a program of its own up to version A78, UEFIFind, which was developed for the UBU (UEFI BIOS Updater) project.

## What can be changed

The tree shows far more than can be edited. This is what the GUI and UEFIBuild can do in this version:

| Item | Replace | Make larger or smaller | Insert and remove |
|---|---|---|---|
| Files and sections | yes | yes | yes |
| Microcode updates for Intel processors | yes | yes, with [exceptions](#known-issues) | yes, with [exceptions](#known-issues) |
| Volumes | yes | only in a file or section | no |
| Regions, padding, microcode updates for AMD processors | yes | mostly not | no |
| Files of coreboot | with a [list of changes](common/changelist.md) | if an empty file has room | no |
| Anything else | with a [list of changes](common/changelist.md) | mostly not | no |

What can't be done:

* **New signatures:** only the vendor has the key for them. A question names each signature that a change breaks.
  Firmware that verifies it may not start any more, or may restore the old data.
* **Another layout of the flash:** regions and volumes can't be added or removed, and regions keep their size. An
  ME region from another image has to be as large as the old one, for example.
* **Editing settings and tables:** NVRAM variables, directories of AMD's PSP, partitions of the ME, AMD's memory
  settings (APCB) and the like are shown, but their entries can't be added, removed or resized. One can only be
  replaced by data of the same size, and most checksums in it have to be right already.
* **Changing update capsules for servers with Intel PFR,** as they are signed as a whole.

## What follows a change

Both the GUI and UEFIBuild correct what depends on the changed bytes, and say so:

* **Sizes and checksums** of sections, files and volumes always follow.
* **Hashes** by which vendors protect volumes (AMI, Dell, Insyde, Lenovo and Phoenix) are calculated anew if
  nothing signed covers them, and so are the one of Intel's flash descriptor and those of coreboot. The part of a
  volume that AMI's hash covers grows when a file is added behind it. Those of the segments in images of Qualcomm
  boards are too, with a question about their signature.
* **Checksums of ACPI and Video BIOS tables** follow a patch of their section or a new body for it, if they were right before.
* **Signatures**, and the hashes under them, such as those of Boot Guard, stay as they are, since only the vendor can sign them anew. A question tells which of them won't be right any more.
* **Room:** files move up into empty pad files and free space. Where that isn't enough, three more ways are tried, each only if those before it don't make enough room:
  1. Files move past those that have to stay in their places.
  2. Drivers in packed volumes get another order, which packs better. Most firmware starts them by what they need and not by their order, but nothing in an image can tell, so this is a question. Drivers that use the processor's, the timer's or the interrupt protocols without stating it go first and keep their order, as firmware can crash in some of its starts without it.
  3. Changed data is packed with a larger LZMA window. Otherwise it always keeps the one it had. Firmware may not be able to unpack data with a larger one, and nothing in an image can tell, so this is a question too. Drivers keep their order where the larger window alone makes enough room.

## Searching images from the command line

UEFIExtract lists the GUIDs of the files that hold a pattern, also in packed data, and dumps them too if asked:

```
UEFIExtract image.bin find body text:Setup
UEFIExtract image.bin find body text:Setup --dump
```

* **Pattern:** hex digits, with `.` for any digit, or a text behind `text:`, which is found in ASCII and UTF-16, in small and capital letters. Option `-p` of a dump takes the same patterns.
* **Scope:** `header` searches the headers of volumes, files and sections, `body` all other data, and `all` both.
* **Result:** one line for each file, with zeros for data that is in no file. `--count` prints the number of lines instead, and `--sections` adds the type of the section with the pattern, as option `-t` of a dump takes it. Nothing else goes to the standard output.
* **Exit codes:** 0 if anything was found, 8 if not, and other codes for errors. The reason goes to the standard error output.
* **Many patterns:** `find file` takes a text file with one search per line, and parses the image only once. It skips a line that it can't read, and fails at the end then.

These commands take the place of those of UEFIFind:

| Before | Now |
|---|---|
| `UEFIFind image.bin body list PATTERN` | `UEFIExtract image.bin find body PATTERN` |
| `UEFIFind image.bin all count PATTERN` | `UEFIExtract image.bin find all PATTERN --count` |
| `UEFIFind image.bin header sections PATTERN` | `UEFIExtract image.bin find header PATTERN --sections` |
| `UEFIFind image.bin file patterns.txt` | `UEFIExtract image.bin find file patterns.txt` |

The lines of the result and of a file of patterns are the same as before. The search goes into more data now, such as ME firmware, NVRAM and images without volumes, so there can be a line of zeros where there was none, and it finds a pattern that begins in one section and ends in the next.

## Reading the tree with another program

UEFIExtract prints everything it knows about an image in a form that is made for programs, one JSON object per line:

```
UEFIExtract image.bin utef
UEFIExtract image.bin utef --data image.data --info
```

* **Format:** UTEF, the UEFITool Exchange Format. Its [description](common/utef/utef.md), a schema and examples are in `common/utef`.
* **Content:** each item with its type, GUID, place and sizes, and each message with its number and the item it is about. `--info` adds the text that the Information field of UEFITool shows.
* **Data:** `--data` writes a file with the image and all unpacked data behind it. Each item says where in this file its bytes are, so a program doesn't have to unpack anything itself.
* **Errors:** the last line holds the exit code. If the image can't be parsed, the line before says why.
* **In the GUI:** `Export tree` in the `File` menu writes the same lines, and beside them the data file, whose name ends in `.data`.

## Changing images in the GUI

The right-click menu of an item inserts, replaces and removes files and sections, and replaces regions, volumes, padding and microcode updates. Sizes and checksums are corrected, packed data is packed again, and files move where they have to. A microcode update for Intel processors can be replaced by a larger or smaller one, removed, or get another one next to it: the updates behind it move, and the entries of the [Intel Firmware Interface Table](https://edc.intel.com/content/www/us/en/design/products-and-solutions/software-and-services/firmware-and-bios/firmware-interface-table/firmware-interface-table/) (FIT) follow them, come and go. `Keep in place` holds an item where it is, whatever moves around it.

* The tree goes on showing the opened image, with the changes in its `Action` column. Nothing is written until the image is saved, and `Ctrl+Z` takes the last change back.
* The `Builder` tab says whether the image can be saved, what is in the way, and what the changes lead to. Its log tells what was done and why.
* Before the image is saved, it asks about what only the user can decide, such as a hash that the firmware may check and that won't be right any more.
* A new image never takes the place of the opened one.
* If an item is in the image several times, a question offers to change all of its copies.
* The `File` menu saves the changes as a list, which can be loaded for another image, and which UEFIBuild takes too. If its name ends in `.utef`, the list is written in the [UEFITool Exchange Format](common/utef/utef.md).

## Changing images from the command line

UEFIBuild applies a list of changes to an image. It says what the changes lead to, and writes the new image and a log only if nothing stands against it:

```
UEFIBuild image.bin changes.txt --plan
UEFIBuild image.bin changes.txt -o new.bin
```

The list is a text file with one change per line, described in [changelist.md](common/changelist.md), or one in the [UEFITool Exchange Format](common/utef/utef.md), for programs that make lists. A single change can be given in the same words instead of a list:

```
UEFIBuild image.bin replace 4A538818-5AE0-4EB2-B2EB-488B23657022 10 body driver.efi -o new.bin
UEFIBuild image.bin remove 8C783970-F02A-4A4D-AF09-8797A51EEC8D -o new.bin
```

* **Questions:** some changes only the user can decide about, such as one that breaks a hash the firmware may check. Such a question stops UEFIBuild until it is answered with `--allow` and the name it shows, for example `--allow broken-hash`.
* **Refusals:** a change that would leave the image damaged, or has no room, is refused, and no option allows it.
* **Exit codes:** 0 done, 1 wrong arguments, 2 a list with a mistake or for another image, 3 refused, 4 open questions, 5 nothing to change, 6 a file that can't be read or written, 7 not enough memory. With any code but 0 there is no new image, and older files stay as they were.
* **For other programs:** with `--utef` it all comes as lines of JSON in the [UEFITool Exchange Format](common/utef/utef.md), together with the items that each line of the list means. `--log` adds what was done.

These commands take the place of those of the tools of versions up to 0.28. Where a file or section is in the image several times, UEFIReplace changed the first one unless it got `-all`. UEFIBuild lists them instead, and the change has to say which one it means, for example `1/2` behind the GUID and the type:

| Before | Now |
|---|---|
| `UEFIPatch image.bin patches.txt -o new.bin` | `UEFIBuild image.bin patches.txt -o new.bin` |
| `UEFIPatch image.bin -p "GUID 10 P:01:02" -o new.bin` | `UEFIBuild image.bin GUID 10 P:01:02 -o new.bin` |
| `UEFIReplace image.bin GUID 10 body.efi -o new.bin` | `UEFIBuild image.bin replace GUID 10 body body.efi -o new.bin` |
| `UEFIReplace image.bin GUID 10 section.sct -o new.bin -asis` | `UEFIBuild image.bin replace GUID 10 section.sct -o new.bin` |
| `UEFIReplace image.bin GUID 10 body.efi -o new.bin -all` | `UEFIBuild image.bin replace GUID 10 all body body.efi -o new.bin` |

## Alternatives

Right now there are some alternatives to UEFITool that you could find useful too:
* **[FMMT](https://github.com/tianocore/edk2/tree/master/BaseTools/Source/Python/FMMT)** by TianoCore. Python-based open source toolset for modifying EDK2-based UEFI firmware images. Does not support any IBV customizations, but is _official_, and lives in EDK2 repository.
* **[Fiano](https://github.com/linuxboot/fiano)** by Google and Facebook. Go-based cross-platform open source toolset for modifying UEFI firmware images.
* **[PhoenixTool](https://forums.mydigitallife.net/threads/tool-to-insert-replace-slic-in-phoenix-insyde-dell-efi-bioses.13194)** by [AndyP](https://forums.mydigitallife.net/members/andyp.39295). Windows-only freeware GUI application written in C#. Used mostly for SLIC-related modifications, but it is not limited to this task. Requires Microsoft .NET 3.5 to work properly. Supports unpacking firmware images from various vendor-specific formats like encrypted HP update files and Dell installers.
* **[uefi-firmware-parser](https://github.com/theopolis/uefi-firmware-parser)** by [Teddy Reed](https://github.com/theopolis). Cross-platform open source console application written in Python. Very tinker-friendly due to use of Python. Can be used in scripts to automate firmware patching.
* **[Chipsec](https://github.com/chipsec/chipsec)** by Intel. Cross-platform partially open source console application written in Python and C. Can be used to test Intel-based platforms for various security-related misconfigurations, but also has NVRAM parser and other components aimed to firmware modification.
* **[CERT UEFI Parser](https://pypi.org/project/cert-uefi-parser/)** by CERT. Open source toolset for parsing firmware images written in Python.

## Installation

You can either use [pre-built binaries](https://github.com/LongSoft/UEFITool/releases) or build the binaries yourself.  
* To build a binary that uses Qt library (UEFITool) you need a C++ compiler and an instance of [Qt5 or Qt6](https://www.qt.io) library. Install both of them, get the sources, generate makefiles using qmake in a separate build folder (`mkdir build && cd build && qmake ../UEFITool/uefitool.pro`) and use your system's make command on that generated files (i.e. `nmake release`, `make release` and so on). If qmake runs in the repository root on Linux, the `UEFITool` binary goes into `bin`, because the `UEFITool` folder there has its name. Qt6-based builds can also use CMAKE as an alternative build system (`cmake -S . -B build && cmake --build build`).
* To build a binary that doesn't use Qt (UEFIExtract, UEFIBuild), you need a C++ compiler and [CMAKE](https://cmake.org) utility to generate a makefile for your OS and build environment. Install both of them, get the sources, generate makefiles using cmake in a separate build folder (`cmake -S UEFIExtract -B build-uefiextract`) and build with `cmake --build build-uefiextract`, which runs your system's make command on the generated files. Don't build in the repository root: the `UEFIExtract` binary would then get the name of the `UEFIExtract` folder. Non-Qt builds can also use Meson as an alternative build system.

## Known issues

* Some vendor-specific firmware update files can be opened incorrectly or can't be opened at all. This includes encrypted HP update files, Dell HDR and EXE files, some InsydeFlash FD files and so on. Enabling support for such files will require massive amount of reverse-engineering which is almost pointless because the updated image can be obtained from BIOS chip where it's already decrypted and unpacked.
* A new microcode update needs an entry in the FIT, so it can only be added if the FIT has an unused entry, leads to an empty place for one, or has empty bytes behind it. An update that no entry leads to can't move or be removed, and neither can those in packed data, as nothing tells how firmware finds them. An update in packed data, in a coreboot file or in a microcode volume of Apple can only be replaced by one of the same size, and so can updates for AMD processors, unless it is the last thing in a raw file or section.

## GUID Database

Every new release includes an update to the database of known UEFI-related GUIDs, built with the help of [Linux Vendor Firmware Service](https://fwupd.org). UEFITool has it built in. UEFIExtract and UEFIBuild read it from a file `guids.csv` in the current folder, and show files without a name of their own by their GUIDs if there is none.

The up-to-date version of that database is [`common/guids.csv`](common/guids.csv). The service has [a list of its own](https://fwupd.org/lvfs/shards/export/csv). In a copy of the sources, `python3 guids.py` adds what is new in it to `common/guids.csv`, and keeps the names and the GUIDs that are there already.
