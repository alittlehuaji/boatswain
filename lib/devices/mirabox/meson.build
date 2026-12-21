libboatswain_devices_ldflags += ['-Wl,--undefined=mirabox_plugin_register_types']

libboatswain_devices_deps += dependency('hidapi-libusb')

libboatswain_devices_sources += files(
  'mirabox.c',
  'mirabox-device-provider.c',
  'mirabox-m18.c',
)

libboatswain_devices_sources += gnome.compile_resources(
  'mirabox-resources',
  'mirabox.gresource.xml',
  c_name: 'mirabox',
)
