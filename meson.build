project('UEFITool', ['c', 'cpp'],
  # version.py reads the version from version.h, so it is written down in one place
  version: run_command('version.py', check: true).stdout().strip(),
  license: 'BSD-2-Clause',
  meson_version: '>=0.47.0',
  # warning_level 2 is -Wall -Wextra, the warnings qmake turns on by default. Without a build type, Meson would
  # make an unoptimized debug build
  default_options : ['c_std=c11', 'cpp_std=c++11', 'warning_level=2', 'buildtype=release'],
)

# All warnings about format strings, also about one that can't be checked. MSVC has no such option
foreach language : ['c', 'cpp']
  add_project_arguments(meson.get_compiler(language).get_supported_arguments(['-Wformat=2']), language: language)
endforeach

zlib = dependency('zlib')

subdir('common')
subdir('UEFIExtract')
subdir('UEFIBuild')
