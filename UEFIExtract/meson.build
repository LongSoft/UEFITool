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
    uefitoolcommon,
  ],
  dependencies: [
    zlib,
  ],
  install: true,
)
