executable(
  'UEFIFind',
  sources: [
    'uefifind_main.cpp',
    'uefifind.cpp',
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
