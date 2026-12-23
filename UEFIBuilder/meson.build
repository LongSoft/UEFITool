executable(
  'UEFIBuilder',
  sources: [
    'uefibuilder_main.cpp',
    'uefibuilder.cpp',
    'arguments.cpp',
    'console.cpp',
    'files.cpp',
  ],
  link_with: [
    uefitoolbuilder,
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
