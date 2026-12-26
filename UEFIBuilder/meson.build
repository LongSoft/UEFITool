executable(
  'UEFIBuilder',
  sources: [
    'uefibuilder_main.cpp',
    'uefibuilder.cpp',
    'arguments.cpp',
    'console.cpp',
  ],
  link_with: [
    uefitoolbuilder,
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
