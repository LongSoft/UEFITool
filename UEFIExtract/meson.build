executable(
  'UEFIExtract',
  sources: [
    'uefiextract_main.cpp',
    'ffsdumper.cpp',
    'patternfinder.cpp',
    'findcommand.cpp',
    'utefcommand.cpp',
    'searchpattern.cpp',
    '../common/console.cpp',
  ],
  link_with: [
    lzma,
    brotli,
    zstd,
    xz,
    uefitoolcommon,
  ],
  dependencies: [
    zlib,
  ],
  install: true,
)
