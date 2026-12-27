executable(
  'UEFIBuild',
  sources: [
    'uefibuild_main.cpp',
    'uefibuild.cpp',
    'arguments.cpp',
    '../common/console.cpp',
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
