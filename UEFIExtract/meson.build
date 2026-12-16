executable(
  'UEFIExtract',
  sources: [
    'uefiextract_main.cpp',
    'ffsdumper.cpp',
    'uefidump.cpp',
  ],
  link_with: [
    lzma,
    brotli,
    xz,
    uefitoolcommon,
  ],
  dependencies: [
    zlib,
  ],
  install: true,
)
